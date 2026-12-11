// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/20/2026
// Date Last Modified: 11/20/2026
// Copyright (c) 2001-2026 DataReel Software Development
// ----------------------------------------------------------- //
/*
This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version, with the additional terms in the
NOTICE file.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program. If not, see <https://www.gnu.org/licenses/>.

NOT FINANCIAL ADVICE: for data analysis only; see NOTICE.
*/
// SPDX-License-Identifier: GPL-3.0-or-later
// ----------------------------------------------------------- //
// human.h: human controls (oca_public python/oca_trader/human.py's twin): what a person tells the CIP trader from
// the OCA windows, read every cycle.
//
//   <mode dir>/human/controls.json       today's standing controls: pause_entries, per coin block / size_factor
//   <mode dir>/human/commands/<id>.json  one-shot commands: cancel_buys, sell_now, cancel_order, raise_stop
// Nothing here buys, raises a size or loosens a limit. A command older than 15 minutes or from another day is
// expired. The trader (trader.h) records 'human_controls' and 'human' ledger lines. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_HUMAN_H__
#define __OCA_TRADER_HUMAN_H__

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "pyobj.h"

namespace oca {
namespace trader {
namespace human {

using py::Obj;

inline Obj f_of(const Obj *v) {       // _f(v): float(v) or None
  if(!v || v->is_none()) return Obj::none();
  double x;
  if(v->kind == Obj::INT) x = (double)v->i;
  else if(v->kind == Obj::FLOAT) x = v->f;
  else if(v->kind == Obj::BOOL) x = v->b ? 1.0 : 0.0;
  else if(v->kind == Obj::STR) {
    std::string s = v->s;
    while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
    while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
    char *end = nullptr;
    x = strtod(s.c_str(), &end);
    if(s.empty() || (end && *end)) return Obj::none();
  } else return Obj::none();
  if(std::isnan(x)) return Obj::none();
  return Obj::number(x);
}

inline Obj read_doc(const std::string &path, bool &ok) {
  ok = false;
  std::ifstream in(path);
  if(!in) return Obj();
  std::stringstream ss;
  ss << in.rdbuf();
  try { Obj d = py::loads(ss.str()); ok = true; return d; } catch(...) { return Obj(); }
}

// load_controls: {'pause': reason or None, 'coins': {coin: {'block': reason or None, 'size_factor': f}}}; None
// for an unreadable (torn) file
inline Obj load_controls(const std::string &mode_dir, const std::string &day) {
  Obj out = Obj::new_dict();
  out.set("pause", Obj::none());
  out.set("coins", Obj::new_dict());
  if(!std::filesystem::exists(mode_dir + "/human/controls.json")) return out;
  bool ok;
  Obj doc = read_doc(mode_dir + "/human/controls.json", ok);
  if(!ok || doc.kind != Obj::DICT) return Obj::none();      // torn: the trader keeps the day's last good controls
  const Obj *d = doc.get("day");
  if(!d || d->pystr() != day) return out;
  const Obj *pe = doc.get("pause_entries");
  if(pe && pe->kind == Obj::DICT && pe->get("all") && pe->get("all")->kind == Obj::BOOL && pe->get("all")->b) {
    const Obj *r = pe->get("reason");
    out.set("pause", Obj::str(r && r->truthy() ? r->pystr() : "paused"));
  }
  const Obj *coins = doc.get("coins");
  if(coins && coins->kind == Obj::DICT) {
    std::vector<std::string> keys;
    for(auto &kv : coins->dict) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end());
    for(auto &k : keys) {
      const Obj *c = coins->get(k);
      if(!c || c->kind != Obj::DICT) continue;
      Obj e = Obj::new_dict();
      e.set("block", Obj::none());
      e.set("size_factor", Obj::number(1.0));
      const Obj *b = c->get("block");
      if(b && b->kind == Obj::BOOL && b->b) {
        const Obj *r = c->get("reason");
        e.set("block", Obj::str(r && r->truthy() ? r->pystr() : "blocked"));
      }
      Obj f = f_of(c->get("size_factor"));
      if(!f.is_none()) {
        double v = f.f, lo = 0.1, hi = 1.0;
        double m = lo >= v ? lo : v;        // max(0.1, f)
        e.set("size_factor", Obj::number(hi <= m ? hi : m));    // min(1.0, ...)
      }
      if(!e.get("block")->is_none() || e.get("size_factor")->f != 1.0) out["coins"].set(k, e);
    }
  }
  return out;
}

struct Command { std::string id; bool ok = false; Obj doc; };

inline std::vector<Command> commands(const std::string &mode_dir) {
  std::vector<Command> out;
  std::error_code ec;
  static const std::regex re("h[0-9a-z]{4,40}\\.json");
  std::vector<std::string> names;
  for(auto &e : std::filesystem::directory_iterator(mode_dir + "/human/commands", ec)) {
    std::string n = e.path().filename().string();
    if(std::regex_match(n, re)) names.push_back(n);
  }
  std::sort(names.begin(), names.end());
  for(auto &n : names) {
    Command c;
    c.id = n.substr(0, n.size() - 5);
    bool ok;
    Obj d = read_doc(mode_dir + "/human/commands/" + n, ok);
    c.ok = ok && d.kind == Obj::DICT;
    if(c.ok) c.doc = d;
    out.push_back(c);
  }
  return out;
}

// seconds of an ET wall time "YYYY-MM-DD[T ]HH:MM[:SS]" or "YYYY-MM-DD" (naive arithmetic, as Python's)
inline bool wall_seconds(const std::string &s, int64_t &out, std::string &date) {
  static const std::regex re("^([0-9]{4})-([0-9]{2})-([0-9]{2})(?:[T ]([0-9]{2}):([0-9]{2})(?::([0-9]{2}))?)?$");
  std::smatch m;
  if(!std::regex_match(s, m, re)) return false;
  int y = std::stoi(m[1]), mo = std::stoi(m[2]), d = std::stoi(m[3]);
  int hh = m[4].matched ? std::stoi(m[4]) : 0, mi = m[5].matched ? std::stoi(m[5]) : 0, ss = m[6].matched ? std::stoi(m[6]) : 0;
  if(mo < 1 || mo > 12 || d < 1 || d > 31 || hh > 23 || mi > 59 || ss > 59) return false;
  out = clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + hh * 3600 + mi * 60 + ss;
  date = s.substr(0, 10);
  return true;
}

inline std::string command_problem(const Command &c, int64_t now_utc) {
  if(!c.ok) return "unreadable";
  const Obj *a = c.doc.get("action");
  std::string act = a && a->kind == Obj::STR ? a->s : "";
  if(act != "cancel_buys" && act != "sell_now" && act != "cancel_order" && act != "raise_stop")
    return "unknown action " + (!a || a->is_none() ? std::string("None") : a->kind == Obj::STR ? "'" + a->s + "'" : a->pystr());
  const Obj *t = c.doc.get("time");
  int64_t ts;
  std::string td;
  if(!t || !wall_seconds(t->pystr(), ts, td)) return "no time";
  clock::Local et = clock::to_et(now_utc);
  int64_t ns = et.days * 86400 + et.hour * 3600 + et.minute * 60 + et.second;
  if(td != et.date() || ns - ts > 15 * 60 || ts > ns + 5 * 60) return "expired";
  return "";
}

}  // namespace human
}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_HUMAN_H__
