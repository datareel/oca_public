// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/19/2026
// Date Last Modified: 11/19/2026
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
// trader_model.h: the trader regression (oca_public python/oca_regression/trader_model.py and oca_trader report.collect
// twin): what the trader's own record says about its rules, by exit mode, entry mode and weekday / weekend, from the
// ledgers of a mode (trading/coinbase/<mode>/<day>.jsonl). It measures and reports; the trade settings change only by
// hand (a dev core first). Shrunk like the CIP fit: a handful of trades says little. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_REGRESSION_TRADER_MODEL_H__
#define __OCA_REGRESSION_TRADER_MODEL_H__

#include <filesystem>
#include <string>
#include <vector>

#include "feeds.h"
#include "regression.h"

namespace oca {
namespace regression {

// report.collect(mode_dir, today) without prices: every round trip of the ledgers, oldest first, and the day count
inline std::vector<Obj> collect(const std::string &mode_dir, long &n_days) {
  std::vector<std::string> paths;
  n_days = 0;
  if(rfs::is_directory(mode_dir))
    for(auto &e : rfs::directory_iterator(mode_dir)) if(e.path().extension() == ".jsonl") paths.push_back(e.path().string());
  std::sort(paths.begin(), paths.end());
  std::vector<Obj> trades;
  for(auto &p : paths) {
    std::string day = rfs::path(p).stem().string();
    int y, m, d;
    char tail;
    if(day.size() != 10 || sscanf(day.c_str(), "%4d-%2d-%2d%c", &y, &m, &d, &tail) != 3 || m < 1 || m > 12 || d < 1 || d > 31) continue;
    oca::trader::Ledger ledger(p, []() { return (int64_t)0; });
    oca::trader::DayState st = ledger.state();
    Obj net, fees;
    std::vector<Obj> t = ocadb::feeds::day_trades(day, st, net, fees);
    trades.insert(trades.end(), t.begin(), t.end());
    n_days++;
  }
  return trades;
}

inline Obj stats(const std::vector<const Obj *> &ts) {
  std::vector<double> nets, pcts;
  for(auto *t : ts) {
    const Obj *n = t->get("Net"), *p = t->get("Net_Pct");
    if(n && n->kind != Obj::NONE) nets.push_back(n->num());
    if(p && p->kind != Obj::NONE) pcts.push_back(p->num());
  }
  std::vector<double> wins;
  for(double p : pcts) wins.push_back(p > WIN ? 1.0 : 0.0);
  Obj o = Obj::new_dict();
  o.set("trades", Obj::integer((long long)ts.size()));
  o.set("net", nets.empty() ? Obj::number(0.0) : Obj::number(py::round(pysum(nets), 2)));
  o.set("avg_net_pct", O(mean(pcts))); o.set("win_rate", O(mean(wins)));
  o.set("weight", Obj::number(py::round(shrink((long)ts.size(), K), 3)));
  return o;
}

inline std::string entry_key(const Obj &t) {
  const Obj *e = t.get("Entry");
  std::string s = e && e->kind == Obj::STR ? e->s : "";
  s = s.substr(0, s.find(' '));
  s = s.substr(0, s.find('('));
  size_t a = s.find_first_not_of(" \t\n\r"), b = s.find_last_not_of(" \t\n\r");
  s = a == std::string::npos ? "" : s.substr(a, b - a + 1);
  return s.empty() ? "unknown" : s;
}

inline Obj trader_fit(const std::string &data_dir, const std::string &mode, int64_t now) {
  long n_days = 0;
  std::vector<Obj> trades = collect(data_dir + "/trading/coinbase/" + mode, n_days);
  std::vector<const Obj *> closed;
  for(auto &t : trades) if(t.get("Result")->text() != "Open") closed.push_back(&t);
  typedef std::function<std::string(const Obj &)> Key;
  std::vector<std::pair<std::string, Key>> dims = {
      {"exit_mode", [](const Obj &t) { std::string e = t.get("Exit_Mode") ? t.get("Exit_Mode")->text() : ""; return e.empty() ? std::string("unknown") : e; }},
      {"entry_mode", entry_key},
      {"weekend", [](const Obj &t) {
         std::string d = t.get("Day")->text();
         int64_t days = clock::days_from_civil(std::stoi(d.substr(0, 4)), (unsigned)std::stoi(d.substr(5, 2)), (unsigned)std::stoi(d.substr(8, 2)));
         return std::string(clock::weekday_of_days(days) >= 5 ? "weekend" : "weekday");
       }}};
  Obj by = Obj::new_dict();
  std::vector<Obj> found;
  for(auto &dim : dims) {
    std::vector<std::pair<std::string, std::vector<const Obj *>>> groups;
    for(auto *t : closed) {
      std::string k = dim.second(*t);
      auto it = std::find_if(groups.begin(), groups.end(), [&](const std::pair<std::string, std::vector<const Obj *>> &g) { return g.first == k; });
      if(it == groups.end()) groups.push_back({k, {t}}); else it->second.push_back(t);
    }
    Obj d = Obj::new_dict();
    for(auto &g : groups) d.set(g.first, stats(g.second));
    by.set(dim.first, d);
  }
  for(auto &dk : by.dict) {
    std::string dn = dk.first;
    for(auto &c : dn) if(c == '_') c = ' ';
    for(auto &grp : dk.second.dict) {
      const Obj &s = grp.second;
      long long n = s.get("trades")->i;
      if(n < 3) continue;
      double avg = is_none(s, "avg_net_pct") ? 0.0 : g(s, "avg_net_pct"), wr = is_none(s, "win_rate") ? 0.0 : g(s, "win_rate");
      std::string sev = avg < -0.01 ? "high" : avg < 0 ? "medium" : "low";
      found.push_back(finding(sev, "Trader " + dn, dn + " " + grp.first + ": " + std::to_string(n) + " trades, " + py::f(100 * wr, 0) + "% won, " +
                                                       py::f(100 * avg, 2, true) + "% a trade, net " + py::f(s.get("net")->num(), 2, true) + " (weight " +
                                                       py::f(s.get("weight")->num(), 2) + ")."));
    }
  }
  if(closed.empty()) found.push_back(finding("info", "Trader", "No closed " + mode + " trades yet."));
  Obj out = Obj::new_dict();
  out.set("generated", Obj::str(stamp_now(now))); out.set("mode", Obj::str(mode));
  Obj in = Obj::new_dict();
  in.set("trades", Obj::integer((long long)closed.size())); in.set("days", Obj::integer(n_days));
  out.set("inputs", in); out.set("groups", by);
  Obj fl = Obj::new_list();
  for(auto &f : found) fl.push(f);
  out.set("findings", fl);
  return out;
}

}  // namespace regression
}  // namespace oca

#endif  // __OCA_REGRESSION_TRADER_MODEL_H__
