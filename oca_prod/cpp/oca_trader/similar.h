// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/24/2026
// Date Last Modified: 11/24/2026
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
// similar.h: similar setups (owner 11/23: "For every trade setup need to look at the learning DB for similar
// setups"; oca_public python/oca_trader/similar.py's twin). Before each entry the trader looks up how setups like
// this one ended:
//
//   the setup      score band (Day_Trade_Score by tens), Collapse_Risk, Entry_Style, Daily_Trend, Intraday_Trend,
//                  Market_Character (entry_gates.h: bot / panic / fomo / normal), the market regime state, the time block (Asia 0-4, Europe 4-9, US 9-16, US evening 16-20,
//                  Asia evening 20-24 ET)
//   the history    every closed trade of the mode's past ledgers (the entry_mode reads, the coin's net after fees
//                  over its cost) and every entered validation record (screeners/cip/validation/learning.jsonl);
//                  the regime of each day from var/oca_market/regime_history.jsonl
//   similar        at least 3 features known on both sides and 75% or more of them equal
//
// One `similar_setups` ledger line per coin and day (n, wins, avg_net_pct). Setting similar_gate: record (default) /
// block (refuse when similar_min_n or more similar setups lost on average) / off; live keeps record. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_SIMILAR_H__
#define __OCA_TRADER_SIMILAR_H__

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "ledger.h"
#include "py_fmt.h"
#include "py_json.h"
#include "pyobj.h"

namespace oca {
namespace trader {
namespace similar {

using py::Obj;

static const char *FEATURES[] = {"score_band", "collapse_risk", "entry_style", "daily_trend", "intraday_trend", "character", "regime", "block"};
static const int MIN_COMPARED = 3;
static const double MIN_SHARE = 0.75;

typedef std::map<std::string, std::string> Features;     // "" = unknown (Python's None)

inline std::string block_of(int hour) {
  if(hour < 0) return "";
  if(hour < 4) return "Asia";
  if(hour < 9) return "Europe";
  if(hour < 16) return "US";
  if(hour < 20) return "US evening";
  if(hour < 24) return "Asia evening";
  return "";
}

inline std::string text_of(const Obj *v) { return v && v->kind == Obj::STR ? v->s : ""; }

inline std::string score_band(const Obj *v) {
  if(!v || !(v->kind == Obj::INT || v->kind == Obj::FLOAT)) return "";
  double x = v->num();
  if(x != x) return "";
  return std::to_string((long long)(std::floor(x / 10) * 10));
}

// features(row, regime, hour): from a plan row or an entry_mode `reads` dict (hour -1 = unknown)
inline Features features(const Obj &row, const std::string &regime, int hour) {
  Features f;
  bool d = row.kind == Obj::DICT;
  f["score_band"] = d ? score_band(row.get("Day_Trade_Score")) : "";
  f["collapse_risk"] = d ? text_of(row.get("Collapse_Risk")) : "";
  f["entry_style"] = d ? text_of(row.get("Entry_Style")) : "";
  f["daily_trend"] = d ? text_of(row.get("Daily_Trend")) : "";
  f["intraday_trend"] = d ? text_of(row.get("Intraday_Trend")) : "";
  f["character"] = d ? text_of(row.get("Market_Character")) : "";
  f["regime"] = regime;
  f["block"] = block_of(hour);
  return f;
}

inline std::vector<std::pair<std::string, std::string>> regime_days(const std::string &path) {
  std::vector<std::pair<std::string, std::string>> out;
  if(path.empty()) return out;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) {
    Obj r;
    try { r = py::loads(line); } catch(...) { continue; }
    if(r.kind != Obj::DICT) continue;
    const Obj *ld = r.get("last_date"), *st = r.get("state");
    if(ld && ld->kind == Obj::STR && st && st->kind == Obj::STR) out.push_back({ld->s, st->s});
  }
  return out;
}

inline std::string regime_on(const std::string &day, const std::vector<std::pair<std::string, std::string>> &days) {
  std::string best;
  for(auto &x : days) if(x.first <= day) best = x.second;
  return best;
}

inline int hour_of(const Obj *t) {
  std::string s = t ? t->pystr() : "";
  if(s.size() < 13 || !isdigit((unsigned char)s[11]) || !isdigit((unsigned char)s[12])) return -1;
  return (s[11] - '0') * 10 + (s[12] - '0');
}

struct Past { std::string source, day, product; Features f; double net_pct = 0; };

inline bool is_day_file(const std::string &stem) { return stem.size() == 10 && stem[4] == '-'; }

// history(mode_dir, today, learning_file, regime_history): closed trades of the past ledgers and the entered
// validation records
inline std::vector<Past> history(const std::string &mode_dir, const std::string &today, const std::string &learning_file,
                                 const std::string &regime_history) {
  auto days = regime_days(regime_history);
  std::vector<Past> out;
  std::vector<std::string> files;
  std::error_code ec;
  if(std::filesystem::is_directory(mode_dir, ec))
    for(auto &e : std::filesystem::directory_iterator(mode_dir, ec)) {
      auto p = e.path();
      if(p.extension() == ".jsonl" && is_day_file(p.stem().string()) && p.stem().string() < today) files.push_back(p.string());
    }
  std::sort(files.begin(), files.end());
  for(auto &f : files) {
    Ledger led(f, []() { return (int64_t)0; });
    DayState st = led.state();
    std::string day = std::filesystem::path(f).stem().string();
    std::vector<std::string> seen;
    for(auto &r : led.records) {
      const Obj *ev = r.get("event");
      if(!ev || ev->pystr() != "entry_mode") continue;
      std::string product = r.get("product") ? r.get("product")->pystr() : "";
      if(std::find(seen.begin(), seen.end(), product) != seen.end()) continue;
      seen.push_back(product);
      const Holding *h = nullptr;
      for(auto &x : st.holdings) if(x.first == product) { h = &x.second; break; }
      if(!h || h->bought <= 0 || h->qty() != 0 || !h->cost) continue;
      const Obj *reads = r.get("reads");
      Past p{"trade", day, product, features(reads ? *reads : Obj::new_dict(), regime_on(day, days), hour_of(r.get("time"))), h->realized() / h->cost};
      out.push_back(p);
    }
  }
  std::ifstream in(learning_file);
  std::string line;
  while(!learning_file.empty() && std::getline(in, line)) {
    Obj r;
    try { r = py::loads(line); } catch(...) { continue; }
    if(r.kind != Obj::DICT) continue;
    const Obj *en = r.get("entered"), *np = r.get("net_pct");
    if(!en || en->kind != Obj::BOOL || !en->b || !np || !(np->kind == Obj::INT || np->kind == Obj::FLOAT || np->kind == Obj::BOOL)) continue;
    const Obj *td = r.get("trading_day");
    std::string day = td && td->truthy() ? td->pystr() : "";
    if(day.empty() || day >= today) continue;
    const Obj *fe = r.get("features");
    Past p{"validation", day, r.get("product") ? r.get("product")->pystr() : "",
           features(fe && fe->kind == Obj::DICT ? *fe : Obj::new_dict(), regime_on(day, days), -1), np->num()};
    out.push_back(p);
  }
  return out;
}

inline bool is_similar(const Features &a, const Features &b) {
  int compared = 0, same = 0;
  for(const char *k : FEATURES) {
    auto x = a.find(k), y = b.find(k);
    if(x == a.end() || y == b.end() || x->second.empty() || y->second.empty()) continue;
    compared++;
    if(x->second == y->second) same++;
  }
  return compared >= MIN_COMPARED && same >= MIN_SHARE * compared;
}

struct Summary { long long n = 0, wins = 0; bool have_avg = false; double avg = 0; };

inline Summary summarize(const Features &f, const std::vector<Past> &hist) {
  Summary s;
  py::Sum sum;
  for(auto &h : hist) {
    if(!is_similar(f, h.f)) continue;
    s.n++;
    if(h.net_pct > 0) s.wins++;
    sum.add(h.net_pct);
  }
  if(s.n) { s.have_avg = true; s.avg = py::round(sum.value() / (double)s.n, 4); }
  return s;
}

// conditions (owner 11/23-24: balance the numbers with a read of the room): each part of the setup's context scored,
// recorded on the similar_setups line, never acting (shrink or skip only once it has proven itself):
//   regime      winter or bear -2, correction -1            fear_greed   20 or under, or 80 or over -1
//   character   panic -2, fomo -1                            news         bearish on the coin -2, market wide -1
//   similar     3+ similar setups: lost on average -1, won +1
// size_factor: score 0 or more 1.0, -1 to -2 0.5, under that 0.0 (skip)
inline Obj conditions(const std::string &regime, long long fear_greed, const std::string &character, int news, const Summary &s) {
  long long r = regime == "winter" || regime == "bear" ? -2 : regime == "correction" ? -1 : 0;
  long long fg = fear_greed >= 0 && (fear_greed <= 20 || fear_greed >= 80) ? -1 : 0;
  long long ch = character == "panic" ? -2 : character == "fomo" ? -1 : 0;
  long long nw = news == 2 ? -2 : news == 1 ? -1 : 0;
  long long sm = s.n >= 3 && s.have_avg ? (s.avg < 0 ? -1 : s.avg > 0 ? 1 : 0) : 0;
  long long score = r + fg + ch + nw + sm;
  Obj o = Obj::new_dict();
  o.set("score", Obj::integer(score)); o.set("size_factor", Obj::number(score >= 0 ? 1.0 : score >= -2 ? 0.5 : 0.0));
  o.set("regime", Obj::integer(r)); o.set("fear_greed", Obj::integer(fg)); o.set("character", Obj::integer(ch));
  o.set("news", Obj::integer(nw)); o.set("similar", Obj::integer(sm));
  return o;
}

}  // namespace similar
}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_SIMILAR_H__
