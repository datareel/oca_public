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
// trade_prints.h: a summary of a coin's last public trades (owner 11/23: recognize when the bots dominate the chart;
// oca_public python/oca_market/trade_prints.py's twin). market_follow keeps one line per top 10 coin and pass in
// var/oca_market/trades/<ET day>/<P>.jsonl:
//
//   n               trades read (the last 100)        span_sec       seconds from the oldest to the newest
//   buy_share       the share of BUY taker trades      median_size    the median size (base units)
//   top_size_share  the share of trades with the most common size (bots repeat sizes)
//   small_share     the share of trades under $50 (bot slicing)
//
// Patterns, not predictions. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_MARKET_TRADE_PRINTS_H__
#define __OCA_MARKET_TRADE_PRINTS_H__

#include <algorithm>
#include <map>
#include <string>
#include <vector>

#include "py_fmt.h"
#include "pyobj.h"
#include "records.h"

namespace oca {
namespace prints {

using py::Obj;

inline double field(const nlohmann::json &t, const char *k) {
  if(!t.is_object() || !t.contains(k)) return records::nan();
  const auto &v = t[k];
  if(v.is_number()) return v.get<double>();
  if(v.is_string()) {
    std::string s = v.get<std::string>();
    char *end = nullptr;
    double x = std::strtod(s.c_str(), &end);
    return end && !*end && !s.empty() ? x : records::nan();
  }
  return records::nan();
}

inline Obj summary(const std::string &pid, const nlohmann::json &trades, const std::string &stamp) {
  std::vector<double> sizes;
  std::vector<std::string> size_text;
  std::vector<int64_t> times;
  long long buys = 0, small = 0;
  for(auto &t : trades) {
    double px = field(t, "price"), sz = field(t, "size");
    if(!(px > 0) || !(sz > 0)) continue;
    sizes.push_back(sz);
    size_text.push_back(t["size"].is_string() ? t["size"].get<std::string>() : py::repr(sz));
    if(t.contains("side") && t["side"].is_string() && t["side"].get<std::string>() == "BUY") buys++;
    if(px * sz < 50) small++;
    if(t.contains("time") && t["time"].is_string()) {
      std::string s = t["time"].get<std::string>().substr(0, 19);
      if(s.size() == 19) { try { times.push_back(records::parse_utc(s + "Z")); } catch(...) {} }
    }
  }
  Obj o = Obj::new_dict();
  size_t n = sizes.size();
  o.set("time", Obj::str(stamp)); o.set("product_id", Obj::str(pid)); o.set("n", Obj::integer((long long)n));
  if(!n) {
    for(const char *k : {"span_sec", "buy_share", "median_size", "top_size_share", "small_share"}) o.set(k, Obj::none());
    return o;
  }
  std::map<std::string, long long> count;
  long long top = 0;
  for(auto &s : size_text) top = std::max(top, ++count[s]);
  std::vector<double> sorted = sizes;
  std::sort(sorted.begin(), sorted.end());
  double med = n % 2 ? sorted[n / 2] : (sorted[n / 2 - 1] + sorted[n / 2]) / 2;
  o.set("span_sec", times.empty() ? Obj::none() : Obj::integer(*std::max_element(times.begin(), times.end()) - *std::min_element(times.begin(), times.end())));
  o.set("buy_share", Obj::number(py::round((double)buys / (double)n, 4)));
  o.set("median_size", Obj::number(med));
  o.set("top_size_share", Obj::number(py::round((double)top / (double)n, 4)));
  o.set("small_share", Obj::number(py::round((double)small / (double)n, 4)));
  return o;
}

}  // namespace prints
}  // namespace oca

#endif  // __OCA_MARKET_TRADE_PRINTS_H__
