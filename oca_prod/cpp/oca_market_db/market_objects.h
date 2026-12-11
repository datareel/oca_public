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
// market_objects.h: the market database's classes (FORMAT.md, class ids 1-19). One OCA day (the US Eastern
// calendar day) per database day:
//
//   MarketDay                        the day (root)
//     CoinDay                        one product's day (BTC-USD): its day bar, status and source
//       CandleSet                    its candles of one granularity (1m, 5m, 15m, 1h, 6h, 1d) for the day
//       BookSnapshot                 one order book picture (best bid / ask, spread, depth within 2%, top levels)
//       PeakProfile                  its hour-of-week activity profile and peak windows (US Eastern)
//
// The members are the names oca_public's JSONL uses. Every number that is not available is NaN, never 0.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_MARKET_OBJECTS_H__
#define __OCA_MARKET_OBJECTS_H__

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "ocadb_object.h"

namespace ocamarket {

using ocadb::Object;
using ocadb::Visitor;

enum ClassId : uint16_t { CLS_MARKET_DAY = 1, CLS_COIN_DAY = 2, CLS_CANDLE_SET = 3, CLS_BOOK = 4, CLS_PEAK = 5 };

inline std::string num(double v, int prec = 2) {
  if(std::isnan(v)) return "not available";
  char b[48];
  snprintf(b, sizeof(b), "%.*f", prec, v);
  return b;
}
// A price with the digits it needs (BTC 91234.56, a small coin 0.0004321)
inline std::string px(double v) {
  if(std::isnan(v)) return "not available";
  double a = std::fabs(v);
  int prec = a >= 100 ? 2 : a >= 1 ? 4 : a >= 0.01 ? 6 : 8;
  return num(v, prec);
}
inline std::string usd(double v) {
  if(std::isnan(v)) return "not available";
  double a = std::fabs(v);
  if(a >= 1e9) return "$" + num(v / 1e9, 2) + "B";
  if(a >= 1e6) return "$" + num(v / 1e6, 2) + "M";
  if(a >= 1e3) return "$" + num(v / 1e3, 1) + "K";
  return "$" + num(v, 2);
}

struct MarketDay : Object {
  std::string day;                  // YYYY-MM-DD (US Eastern)
  int64_t weekend = -1;             // 1 Saturday / Sunday
  int64_t products = 0;             // CoinDays under it
  std::string source;               // where the day was filled from (oca_fetch, oca_public jsonl, import)
  MarketDay() : Object(CLS_MARKET_DAY) {}
  const char *class_name() const override { return "MarketDay"; }
  int64_t capacity() const override { return 1024; }
  void members(Visitor &v) override {
    v.str("day", day); v.flag("weekend", weekend); v.i64("products", products); v.str("source", source);
  }
  std::string narrate() const override {
    return "The market day " + day + (weekend == 1 ? " (a weekend day)" : "") + " holds " + std::to_string(products) +
           (products == 1 ? " coin" : " coins") + ", filled from " + (source.empty() ? std::string("an unnamed source") : source) + ".";
  }
};

struct CoinDay : Object {
  // the PRODUCT record (oca_public python/oca_apis/records.py), as last seen in the day; time_us = its timestamp_utc
  std::string product_id;           // BTC-USD
  std::string symbol, name, quote;  // BTC, Bitcoin, USD
  double price = ocadb::nan(), change_24h_pct = ocadb::nan(), volume_24h = ocadb::nan(), quote_volume_24h = ocadb::nan();
  double volume_change_24h_pct = ocadb::nan();
  std::string status;               // online, offline, delisted ...
  int64_t trading_disabled = -1, cancel_only = -1, limit_only = -1, post_only = -1, is_new = -1;
  double base_increment = ocadb::nan(), quote_increment = ocadb::nan(), base_min_size = ocadb::nan();
  std::string source;               // coinbase, kraken, coingecko
  // the OCA day's own bar (US Eastern day), from its candles
  double day_open = ocadb::nan(), day_high = ocadb::nan(), day_low = ocadb::nan(), day_close = ocadb::nan();
  double day_volume = ocadb::nan(), day_quote_volume = ocadb::nan();
  CoinDay() : Object(CLS_COIN_DAY) {}
  const char *class_name() const override { return "CoinDay"; }
  int64_t capacity() const override { return 1024; }   // rewritten in place as the day goes on
  void keys(std::vector<std::string> &p) const override { p.push_back(product_id); }
  void members(Visitor &v) override {
    v.str("product_id", product_id); v.str("symbol", symbol); v.str("name", name); v.str("quote", quote);
    v.f64("price", price); v.f64("change_24h_pct", change_24h_pct); v.f64("volume_24h", volume_24h);
    v.f64("quote_volume_24h", quote_volume_24h); v.f64("volume_change_24h_pct", volume_change_24h_pct);
    v.str("status", status);
    v.flag("trading_disabled", trading_disabled); v.flag("cancel_only", cancel_only); v.flag("limit_only", limit_only);
    v.flag("post_only", post_only); v.flag("new", is_new);
    v.f64("base_increment", base_increment); v.f64("quote_increment", quote_increment);
    v.f64("base_min_size", base_min_size); v.str("source", source);
    v.f64("day_open", day_open); v.f64("day_high", day_high); v.f64("day_low", day_low); v.f64("day_close", day_close);
    v.f64("day_volume", day_volume); v.f64("day_quote_volume", day_quote_volume);
  }
  std::string narrate() const override {
    std::string s = product_id + (name.empty() ? "" : " (" + name + ")");
    std::vector<std::string> parts;
    if(!std::isnan(price)) parts.push_back("is at " + px(price));
    if(!std::isnan(change_24h_pct))
      parts.push_back(std::string(change_24h_pct >= 0 ? "up " : "down ") + num(std::fabs(change_24h_pct)) + "% in 24 hours");
    if(!std::isnan(quote_volume_24h)) parts.push_back("on " + usd(quote_volume_24h) + " of 24 hour volume");
    if(parts.empty()) s += " has no product snapshot for the day";
    for(size_t i = 0; i < parts.size(); i++) s += (i ? ", " : " ") + parts[i];
    if(!std::isnan(day_open))
      s += "; the OCA day opened at " + px(day_open) + " and traded " + px(day_low) + " to " + px(day_high);
    if(trading_disabled == 1) s += "; trading is disabled";
    if(cancel_only == 1) s += "; cancel only";
    if(limit_only == 1) s += "; limit orders only";
    if(post_only == 1) s += "; post only";
    if(is_new == 1) s += "; a new Coinbase listing";
    return s + " (" + (source.empty() ? std::string("source unknown") : source) + ").";
  }
};

struct CandleSet : Object {
  std::string product_id;
  std::string granularity;          // ONE_MINUTE, FIVE_MINUTE, FIFTEEN_MINUTE, THIRTY_MINUTE, ONE_HOUR, TWO_HOUR, SIX_HOUR, ONE_DAY
  std::string source;
  std::vector<double> start;        // candle start, Unix seconds UTC (the CANDLE record's start, as a number)
  std::vector<double> open, high, low, close, volume;
  CandleSet() : Object(CLS_CANDLE_SET) {}
  const char *class_name() const override { return "CandleSet"; }
  bool grows() const override { return true; }      // candles are added through the day
  void keys(std::vector<std::string> &p) const override { p.push_back(product_id); }
  void members(Visitor &v) override {
    v.str("product_id", product_id); v.str("granularity", granularity); v.str("source", source);
    v.f64s("start", start); v.f64s("open", open); v.f64s("high", high); v.f64s("low", low); v.f64s("close", close);
    v.f64s("volume", volume);
  }
  std::string narrate() const override {
    if(start.empty()) return product_id + " has no " + granularity + " candles yet for the day.";
    double hi = -INFINITY, lo = INFINITY, vol = 0;
    for(size_t i = 0; i < start.size(); i++) {
      if(i < high.size() && !std::isnan(high[i])) hi = std::max(hi, high[i]);
      if(i < low.size() && !std::isnan(low[i])) lo = std::min(lo, low[i]);
      if(i < volume.size() && !std::isnan(volume[i])) vol += volume[i];
    }
    return product_id + " has " + std::to_string(start.size()) + " " + granularity + " candles from " + source +
           ": first open " + px(open.empty() ? ocadb::nan() : open.front()) + ", last close " +
           px(close.empty() ? ocadb::nan() : close.back()) + ", range " + px(std::isinf(lo) ? ocadb::nan() : lo) +
           " to " + px(std::isinf(hi) ? ocadb::nan() : hi) + ", " + num(vol, 4) + " traded in the base currency.";
  }
};

struct BookSnapshot : Object {
  // the BOOK record (records.py); time_us = its time
  std::string product_id;
  double best_bid = ocadb::nan(), best_ask = ocadb::nan(), mid = ocadb::nan();
  double spread_pct = ocadb::nan();               // (ask - bid) / mid, percent
  double bid_depth_05 = ocadb::nan(), ask_depth_05 = ocadb::nan();   // USD within 0.5% of the mid
  double bid_depth_2 = ocadb::nan(), ask_depth_2 = ocadb::nan();     // USD within 2% of the mid
  std::string source;
  std::vector<double> bid_px, bid_sz, ask_px, ask_sz;   // the top levels kept (at most 50 a side; may be empty)
  BookSnapshot() : Object(CLS_BOOK) {}
  const char *class_name() const override { return "BookSnapshot"; }
  void keys(std::vector<std::string> &p) const override { p.push_back(product_id); }
  void members(Visitor &v) override {
    v.str("product_id", product_id);
    v.f64("best_bid", best_bid); v.f64("best_ask", best_ask); v.f64("mid", mid); v.f64("spread_pct", spread_pct);
    v.f64("bid_depth_0.5pct_usd", bid_depth_05); v.f64("ask_depth_0.5pct_usd", ask_depth_05);
    v.f64("bid_depth_2pct_usd", bid_depth_2); v.f64("ask_depth_2pct_usd", ask_depth_2);
    v.str("source", source);
    v.f64s("bid_px", bid_px); v.f64s("bid_sz", bid_sz); v.f64s("ask_px", ask_px); v.f64s("ask_sz", ask_sz);
  }
  std::string narrate() const override {
    return product_id + " book: bid " + px(best_bid) + ", ask " + px(best_ask) + ", spread " +
           (std::fabs(spread_pct) < 0.01 ? num(spread_pct, 5) : num(spread_pct, 3)) +
           "%, " + usd(bid_depth_2) + " bid and " + usd(ask_depth_2) + " offered within 2% of the mid (" +
           usd(bid_depth_05) + " / " + usd(ask_depth_05) + " within 0.5%).";
  }
};

struct PeakProfile : Object {
  std::string product_id;
  int64_t days = 0;                 // the days of hourly candles behind it
  double threshold = ocadb::nan();  // the activity a peak hour reaches (1.2 = 20% busier than an average hour)
  // 168 hour-of-week buckets, 0 = Monday 00:00 ET ... 167 = Sunday 23:00 ET (NaN = no candles in the bucket)
  // (peak_hours.py PROFILE_COLUMNS)
  std::vector<double> n, quote_volume, range_pct, ret_pct, up_frac, vol_index, range_index, activity;
  // the peak windows, busiest first (peak_hours.py WINDOW_COLUMNS, prefixed window_)
  std::vector<double> window_start_how, window_end_how, window_hours, window_activity, window_ret_pct, window_up_frac;
  std::vector<std::string> windows; // their labels, "Wed 09:00 - Wed 12:00"
  PeakProfile() : Object(CLS_PEAK) {}
  const char *class_name() const override { return "PeakProfile"; }
  void keys(std::vector<std::string> &p) const override { p.push_back(product_id); }
  void members(Visitor &v) override {
    v.str("product_id", product_id); v.i64("days", days); v.f64("threshold", threshold);
    v.f64s("n", n); v.f64s("quote_volume", quote_volume); v.f64s("range_pct", range_pct); v.f64s("ret_pct", ret_pct);
    v.f64s("up_frac", up_frac); v.f64s("vol_index", vol_index); v.f64s("range_index", range_index);
    v.f64s("activity", activity);
    v.f64s("window_start_how", window_start_how); v.f64s("window_end_how", window_end_how);
    v.f64s("window_hours", window_hours); v.f64s("window_activity", window_activity);
    v.f64s("window_ret_pct", window_ret_pct); v.f64s("window_up_frac", window_up_frac);
    v.strs("windows", windows);
  }
  std::string narrate() const override {
    std::string w;
    for(size_t i = 0; i < windows.size() && i < 4; i++) w += (i ? ", " : "") + windows[i];
    if(windows.size() > 4) w += " and " + std::to_string(windows.size() - 4) + " more";
    return product_id + " peak hours from " + std::to_string(days) + " days of hourly candles (US Eastern): " +
           (w.empty() ? std::string("no window is busy enough") : w) + ".";
  }
};

inline const ocadb::ClassTable &classes() {
  static ocadb::ClassTable t = []() {
    ocadb::ClassTable x;
    x.add<MarketDay>(); x.add<CoinDay>(); x.add<CandleSet>(); x.add<BookSnapshot>(); x.add<PeakProfile>();
    return x;
  }();
  return t;
}

// The event ids (FORMAT.md)
inline std::string day_id(const std::string &day) { return "market:" + day; }
inline std::string coin_id(const std::string &day, const std::string &p) { return "market:" + day + ":coin:" + p; }
inline std::string candles_id(const std::string &day, const std::string &p, const std::string &g) {
  return "market:" + day + ":candles:" + p + ":" + g;
}
inline std::string book_id(const std::string &day, const std::string &p, const std::string &hhmmss) {
  return "market:" + day + ":book:" + p + ":" + hhmmss;
}
inline std::string peak_id(const std::string &day, const std::string &p) { return "market:" + day + ":peak:" + p; }

}  // namespace ocamarket

#endif  // __OCA_MARKET_OBJECTS_H__
