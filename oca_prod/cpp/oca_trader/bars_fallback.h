// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/23/2026
// Date Last Modified: 12/23/2026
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
// bars_fallback.h: a trader cycle's 5 minute bars when the market data providers are down (oca_public
// python/oca_trader/bars_fallback.py's twin). The 12/23 simulator night: with Coinbase (503) and Kraken (520) down
// together, two trader cycles spent their whole 240 s slot in download retries and were stopped, so the open
// position's exits were left to the bracket alone.
//
//   CycleBars(fetch, market_dir, budget_sec, now)   a bars loader: fetch(product) while the cycle's download time is
//                                                   under budget_sec (0 = no cap) and no download failed yet; then
//                                                   (and for the product whose download failed) the last 3 hours from
//                                                   market_follow's cache, var/oca_market/candles/FIVE_MINUTE/<ET day>/
//                                                   <product>.jsonl, when its newest bar closed 30 minutes ago or less
//   cached(market_dir, product, now)                those cached CANDLE rows, oldest first (none when missing or stale)
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_BARS_FALLBACK_H__
#define __OCA_TRADER_BARS_FALLBACK_H__

#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "bars.h"
#include "oca_clock.h"

namespace oca {
namespace trader {
namespace fallback {

const int64_t STALE_SEC = 30 * 60;

inline int64_t utc_of(const std::string &s) {
  int y, mo, d, hh, mm, ss;
  if(sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &hh, &mm, &ss) != 6) return 0;
  return clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + hh * 3600 + mm * 60 + ss;
}

inline std::vector<py::Row> cached(const std::string &market_dir, const std::string &product, int64_t now) {
  std::vector<py::Row> out;
  if(market_dir.empty()) return out;
  std::map<int64_t, py::Row> rows;                 // a bar written again (a later download) wins
  int64_t today = clock::oca_day(now);
  for(int64_t d = today - 1; d <= today; d++) {
    std::ifstream in(market_dir + "/candles/FIVE_MINUTE/" + clock::day_string(d) + "/" + product + ".jsonl");
    std::string line;
    while(std::getline(in, line)) {
      if(line.empty()) continue;
      py::Row r;
      try { r = bars::parse_row(line); } catch(...) { continue; }
      int64_t t = utc_of(r.s("start"));
      if(t && now - 3 * 3600 <= t && t < now) rows[t] = r;
    }
  }
  for(auto &kv : rows) out.push_back(kv.second);
  if(out.empty() || now - (rows.rbegin()->first + 300) > STALE_SEC) out.clear();
  return out;
}

template <class T>
struct CycleBars {
  std::function<T(const std::string &)> fetch;
  std::function<T(const std::vector<py::Row> &)> to_frame;
  std::string market_dir;
  long long budget_sec = 30;
  int64_t now = 0;
  std::function<double()> mono = []() {
    return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  };
  std::function<void(const std::string &)> log = [](const std::string &) {};
  double spent = 0;
  std::string down;                                // the first failed download's error: the cache from then on

  T operator()(const std::string &product) {
    std::string err = down;
    if(err.empty() && budget_sec && spent >= budget_sec) err = "the cycle spent its " + std::to_string(budget_sec) + " s of downloads";
    if(err.empty()) {
      double t0 = mono();
      try {
        T out = fetch(product);
        spent += mono() - t0;
        return out;
      } catch(const std::exception &e) {           // every provider failed: no retry this cycle
        spent += mono() - t0;
        err = down = e.what();
        if(err.empty()) err = down = "error";
      }
    }
    std::vector<py::Row> rows = cached(market_dir, product, now);
    if(rows.empty()) throw std::runtime_error(product + ": no fresh bars (" + err + ") and no recent cache");
    clock::Local l = clock::to_et(utc_of(rows.back().s("start")) + 300);
    char hm[8];
    snprintf(hm, sizeof(hm), "%02d:%02d", (int)l.hour, (int)l.minute);
    log(product + ": no fresh bars (" + err + "), using the cache from " + hm);
    return to_frame(rows);
  }
};

}  // namespace fallback
}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_BARS_FALLBACK_H__
