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
// universe.h: the CIP candidate list and the gainers lists (oca_public python/oca_cip/universe.py and the
// snapshot of python/oca_cip/market.py): every Coinbase coin quoted in USD, minus stablecoins, wrapped tokens and
// coins too thin to day trade, ranked by the pre-screen score (24 hour dollar volume on a log scale 40, the 24
// hour move 40, volume growth 20). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CIP_UNIVERSE_H__
#define __OCA_CIP_UNIVERSE_H__

#include <algorithm>
#include <cmath>
#include <numeric>
#include <set>
#include <string>
#include <vector>

#include "frame.h"
#include "records.h"
#include "signals.h"

namespace oca {
namespace cip {

inline const std::vector<std::string> &SNAPSHOT_COLUMNS() {
  static const std::vector<std::string> v = {"product_id", "symbol", "name", "quote", "price", "change_24h_pct", "volume_24h",
                                             "quote_volume_24h", "volume_change_24h_pct", "status", "new", "timestamp_utc", "source"};
  return v;
}

inline bool is_true(const Value *v) {
  if(!v) return false;
  switch(v->kind) {
    case Value::BOOL: return v->b;
    case Value::INT: return v->i != 0;
    case Value::FLOAT: return std::isnan(v->f) ? false : v->f != 0;   // fillna(False).astype(bool)
    case Value::STR: return !v->s.empty();
    default: return false;
  }
}

// Sort rows by a float column, descending, NaN last (stable: pandas' quicksort keeps the order of rows that tie
// only when there are few; ties are rare in real volumes)
inline void sort_desc(std::vector<Row> &rows, const std::string &col) {
  std::stable_sort(rows.begin(), rows.end(), [&](const Row &a, const Row &b) {
    double x = a.f(col), y = b.f(col);
    if(std::isnan(x)) return false;
    if(std::isnan(y)) return true;
    return x > y;
  });
}

// market.MarketData.snapshot: the products that can trade now, SNAPSHOT_COLUMNS, most traded first
inline std::vector<Row> snapshot_frame(const std::vector<Row> &products) {
  std::vector<Row> out;
  for(auto &p : products) {
    const Value *st = p.get("status");
    std::string s = st && st->kind == Value::STR ? st->s : "";
    if(is_true(p.get("trading_disabled"))) continue;
    if(!(s == "online" || s.empty())) continue;
    out.push_back(py::ordered(p, SNAPSHOT_COLUMNS()));
  }
  sort_desc(out, "quote_volume_24h");
  return out;
}

inline const std::set<std::string> &WRAPPED() {
  static const std::set<std::string> s = {"WBTC", "CBBTC", "TBTC", "WETH", "CBETH", "STETH", "WSTETH", "RETH", "LSETH", "METH", "MSOL",
                                          "JITOSOL", "BSOL", "CBSOL", "JUPSOL", "PAXG", "XAUT", "WAXL", "WCFG", "WLUNA", "WAMPL"};
  return s;
}

inline double log_points(double v, double lo, double hi, double points) {
  if(v != v || v <= 0) return 0.0;
  double x = (std::log10(v) - std::log10(lo)) / (std::log10(hi) - std::log10(lo));
  double c = x < 0.0 ? 0.0 : x;          // max(0.0, x)
  if(std::isnan(x)) c = 0.0;
  double m = 1.0 < c ? 1.0 : c;          // min(1.0, c)
  return points * m;
}

inline double to_numeric(const Value *v) {
  if(!v) return NaN;
  if(v->kind == Value::STR) return py::num(v->s);
  return v->as_float();
}

// build_universe: rows that pass the floors, best pre-screen score first (Product = product id)
inline std::vector<Row> build_universe(const std::vector<Row> &snapshot, const Settings &st) {
  std::vector<Row> df;
  std::set<std::string> quotes;
  for(auto q : st.quotes) quotes.insert(providers::upper(q));
  for(auto &r : snapshot) {
    if(!quotes.count(providers::upper(r.s("quote")))) continue;
    if(!st.include_stablecoins && records::is_stablecoin(r.s("symbol"))) continue;
    if(WRAPPED().count(providers::upper(r.s("symbol")))) continue;
    Row x = r;
    for(const char *c : {"price", "change_24h_pct", "quote_volume_24h", "volume_change_24h_pct"}) x[c] = num(to_numeric(r.get(c)));
    df.push_back(x);
  }
  // Volume_Rank: rank(ascending=False, method='first') before the floors (NaN gets no rank)
  std::vector<size_t> idx(df.size());
  std::iota(idx.begin(), idx.end(), 0);
  std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
    double x = df[a].f("quote_volume_24h"), y = df[b].f("quote_volume_24h");
    if(std::isnan(x)) return false;
    if(std::isnan(y)) return true;
    return x > y;
  });
  size_t rank = 1;
  for(size_t i : idx) df[i]["Volume_Rank"] = num(std::isnan(df[i].f("quote_volume_24h")) ? NaN : (double)rank++);
  std::vector<Row> out;
  for(auto &r : df)
    if(r.f("quote_volume_24h") >= st.min_quote_volume && r.f("price") > st.min_price) out.push_back(r);
  if(out.empty()) return out;
  for(auto &r : out) {
    double change = r.f("change_24h_pct") / 100;
    double vg = r.f("volume_change_24h_pct") / 100;
    if(std::isnan(vg)) vg = 0;
    double ch = std::fabs(change);
    double chc = std::isnan(ch) ? ch : (ch > 0.20 ? 0.20 : ch);
    double vgc = vg < 0 ? 0 : (vg > 2.0 ? 2.0 : vg);
    double pre = log_points(r.f("quote_volume_24h"), st.min_quote_volume, 1e9, 40) + chc / 0.20 * 40 + vgc / 2.0 * 20;
    r["Pre_Score"] = num(np_round(pre, 1));
    r["Product"] = *r.get("product_id");
    r["Change"] = num(change);
  }
  // sort_values(['Pre_Score', 'quote_volume_24h'], ascending=False): stable, NaN last
  std::stable_sort(out.begin(), out.end(), [](const Row &a, const Row &b) {
    for(const char *c : {"Pre_Score", "quote_volume_24h"}) {
      double x = a.f(c), y = b.f(c);
      bool xn = std::isnan(x), yn = std::isnan(y);
      if(xn != yn) return yn;
      if(!xn && x != y) return x > y;
    }
    return false;
  });
  return out;
}

inline const std::vector<std::string> &GAINER_COLUMNS() {
  static const std::vector<std::string> v = {"Rank", "Product", "Symbol", "Name", "Change", "Price", "Quote_Volume_24h", "RVOL", "Session"};
  return v;
}

// gainers: the biggest gainers by a change column (a fraction), biggest first, capped at top
inline std::vector<Row> gainers(const std::vector<Row> &rows, const std::string &col, int top, double min_change) {
  std::vector<Row> out;
  for(auto &r : rows) {
    double c = to_numeric(r.get(col));
    if(c >= min_change) { Row x = r; x["Change"] = num(c); out.push_back(x); }
  }
  sort_desc(out, "Change");
  if((int)out.size() > top) out.resize(top);
  std::vector<Row> res;
  long long rank = 1;
  for(auto &r : out) {
    Row x = r;
    x["Rank"] = integer(rank++);
    res.push_back(py::ordered(x, GAINER_COLUMNS()));
  }
  return res;
}

inline std::vector<Row> universe_gainers(const std::vector<Row> &universe, int top, double min_change) {
  std::vector<Row> u;
  for(auto &r : universe) {
    Row x;
    for(auto &kv : r.kv) {
      std::string k = kv.first == "symbol" ? "Symbol" : kv.first == "name" ? "Name" : kv.first == "price" ? "Price"
                      : kv.first == "quote_volume_24h" ? "Quote_Volume_24h" : kv.first;
      x[k] = kv.second;
    }
    u.push_back(x);
  }
  return gainers(u, "Change", top, min_change);
}

}  // namespace cip
}  // namespace oca

#endif  // __OCA_CIP_UNIVERSE_H__
