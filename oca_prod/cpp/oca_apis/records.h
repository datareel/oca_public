// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/18/2026
// Date Last Modified: 11/18/2026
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
// records.h: the record layouts every provider returns (oca_public python/oca_apis/records.py, the same key order:
// the column order of the CSV and JSONL files both sides write). Times are UTC ISO 8601 with a Z. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_RECORDS_H__
#define __OCA_RECORDS_H__

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "py_json.h"

namespace oca {
namespace records {

using py::Row;
using py::Value;

inline const std::vector<std::string> &PRODUCT() {
  static const std::vector<std::string> v = {
      "product_id", "symbol", "name", "quote", "price", "change_24h_pct", "volume_24h", "quote_volume_24h",
      "volume_change_24h_pct", "status",
      "trading_disabled", "cancel_only", "limit_only", "post_only", "new", "base_increment", "quote_increment",
      "base_min_size", "source", "timestamp_utc"};
  return v;
}
inline const std::vector<std::string> &CANDLE() {
  static const std::vector<std::string> v = {"product_id", "start", "open", "high", "low", "close", "volume", "source"};
  return v;
}
inline const std::vector<std::string> &BOOK() {
  static const std::vector<std::string> v = {"product_id", "time", "best_bid", "best_ask", "mid", "spread_pct",
                                             "bid_depth_0.5pct_usd", "ask_depth_0.5pct_usd", "bid_depth_2pct_usd",
                                             "ask_depth_2pct_usd", "source"};
  return v;
}
inline const std::vector<std::string> &TICKER() {
  static const std::vector<std::string> v = {"product_id", "price", "best_bid", "best_ask", "volume_24h", "source",
                                             "timestamp_utc"};
  return v;
}

inline const std::map<std::string, int> &GRANULARITY_SECONDS() {
  static const std::map<std::string, int> m = {{"ONE_MINUTE", 60},  {"FIVE_MINUTE", 300}, {"FIFTEEN_MINUTE", 900},
                                               {"THIRTY_MINUTE", 1800}, {"ONE_HOUR", 3600}, {"TWO_HOUR", 7200},
                                               {"SIX_HOUR", 21600}, {"ONE_DAY", 86400}};
  return m;
}

// Dollar-pegged coins: no trend to trade
inline bool is_stablecoin(const std::string &product_id) {
  static const std::set<std::string> s = {"USDT", "USDC", "DAI", "PYUSD", "USDS", "FDUSD", "TUSD", "GUSD", "USDP", "EURC",
                                          "PAX", "RLUSD", "USD1", "USDE", "FRAX", "LUSD", "BUSD", "GYEN", "EUROC"};
  std::string base = product_id.substr(0, product_id.find('-'));
  for(auto &c : base) c = (char)toupper((unsigned char)c);
  return s.count(base) > 0;
}

inline double nan() { return std::numeric_limits<double>::quiet_NaN(); }

// Unix seconds -> "2026-11-18T12:00:00Z"
inline std::string utc_iso(int64_t t) {
  time_t x = (time_t)t;
  struct tm u;
  gmtime_r(&x, &u);
  char b[32];
  strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%SZ", &u);
  return b;
}

// "2026-11-18T12:00:00Z" -> Unix seconds (-1 when it is not that)
inline int64_t parse_utc(const std::string &s) {
  struct tm t = {};
  if(sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) != 6)
    return -1;
  t.tm_year -= 1900; t.tm_mon -= 1;
  return (int64_t)timegm(&t);
}

// Best bid / ask, mid, spread % and the USD resting within 0.5% and 2% of the mid (records.book_metrics)
inline Row book_metrics(std::vector<std::pair<double, double>> bids, std::vector<std::pair<double, double>> asks) {
  std::stable_sort(bids.begin(), bids.end(), [](const auto &a, const auto &b) { return -a.first < -b.first; });
  std::stable_sort(asks.begin(), asks.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
  Row out;
  out["best_bid"] = Value::number(nan()); out["best_ask"] = Value::number(nan());
  out["mid"] = Value::number(nan()); out["spread_pct"] = Value::number(nan());
  const double pcts[2] = {0.5, 2.0};
  const char *names[2] = {"0.5", "2"};
  for(int k = 0; k < 2; k++) {
    out[std::string("bid_depth_") + names[k] + "pct_usd"] = Value::number(0.0);
    out[std::string("ask_depth_") + names[k] + "pct_usd"] = Value::number(0.0);
  }
  if(bids.empty() || asks.empty()) return out;
  double bid = bids[0].first, ask = asks[0].first;
  double mid = (bid + ask) / 2;
  out["best_bid"] = Value::number(bid); out["best_ask"] = Value::number(ask); out["mid"] = Value::number(mid);
  out["spread_pct"] = Value::number((ask - bid) / mid * 100);
  for(int k = 0; k < 2; k++) {
    double pct = pcts[k];
    double lo = mid * (1 - pct / 100), hi = mid * (1 + pct / 100);
    py::Sum sb, sa;                          // sum(p * s for ...) as Python adds
    for(auto &l : bids) if(l.first >= lo) sb.add(l.first * l.second);
    for(auto &l : asks) if(l.first <= hi) sa.add(l.first * l.second);
    out[std::string("bid_depth_") + names[k] + "pct_usd"] = Value::number(sb.value());
    out[std::string("ask_depth_") + names[k] + "pct_usd"] = Value::number(sa.value());
  }
  return out;
}

}  // namespace records
}  // namespace oca

#endif  // __OCA_RECORDS_H__
