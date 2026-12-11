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
// planner.h: the trader's pure functions (oca_public python/oca_trader strategy.py, planner.py and risk.py):
// the 5 minute reads, entry and exit modes, the trader universe gates, position sizes, the order intents
// (buy chunks, bracket exits, the flatten), the entry checks, the automatic kill switch reasons, the peak
// window, and the kill file. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_PLANNER_H__
#define __OCA_TRADER_PLANNER_H__

#include <openssl/sha.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "ledger.h"
#include "oca_clock.h"
#include "pd.h"
#include "py_fmt.h"
#include "pyobj.h"
#include "trade_settings.h"

namespace oca {
namespace trader {

using opt = std::optional<double>;
using pd::NaN;

// num(value): a float, or nothing for missing / NaN / text
inline opt num(const Obj *v) {
  if(!v) return std::nullopt;
  double x;
  switch(v->kind) {
    case Obj::INT: x = (double)v->i; break;
    case Obj::FLOAT: x = v->f; break;
    case Obj::BOOL: x = v->b ? 1.0 : 0.0; break;
    case Obj::STR: {
      x = py::num(v->s);
      break;
    }
    default: return std::nullopt;
  }
  if(std::isnan(x)) return std::nullopt;
  return x;
}
inline opt num(const Obj &r, const std::string &k) { return num(r.get(k)); }

inline bool truthy(const Obj *v) {
  if(v && v->kind == Obj::STR) {
    std::string s = v->s;
    while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
    while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
    for(auto &c : s) c = (char)tolower((unsigned char)c);
    return s == "true" || s == "1" || s == "yes";
  }
  opt n = num(v);
  return n && *n != 0;
}

// px(value): 6 significant figures, as the CIP plan
inline opt px(const opt &v) { if(!v) return std::nullopt; return std::strtod(py::g(*v, 6).c_str(), nullptr); }
inline Obj obj(const opt &v) { return v ? Obj::number(*v) : Obj::none(); }
inline std::string text(const Obj &r, const std::string &k) { const Obj *v = r.get(k); return v && v->kind == Obj::STR ? v->s : ""; }

const char *const BOTTOM = "bottom", *const SCALE_IN = "scale_in", *const FULL = "full";
const char *const LADDER = "ladder", *const SPLIT = "split", *const TARGET1 = "target1";

// ---- 5 minute bars ----
struct Bars {
  std::vector<int64_t> time;    // bar start (UTC)
  pd::Series open, high, low, close, volume;
  size_t size() const { return close.size(); }
};

inline bool higher_low(const Bars &b) {
  if(b.size() < 3) return false;
  size_t n = b.size();
  double m = b.low[n - 2] < b.low[n - 3] ? b.low[n - 2] : b.low[n - 3];     // min(lows[-3], lows[-2])
  return b.low[n - 1] > m;
}

// reads(bars): Intraday_Last, Intraday_Trend, Higher_Low
inline Obj reads(const Bars &b) {
  Obj out = Obj::new_dict();
  if(!b.size()) return out;
  double last = b.close.back();
  out.set("Intraday_Last", Obj::number(last));
  out.set("Intraday_Trend", Obj::str("Neutral"));
  out.set("Higher_Low", Obj::boolean(higher_low(b)));
  if(b.size() >= 21) {
    double e9 = pd::ewm_mean(b.close, pd::alpha_from_span(9)).back(), e21 = pd::ewm_mean(b.close, pd::alpha_from_span(21)).back();
    if(last > e21 && e9 > e21) out.set("Intraday_Trend", Obj::str("Bullish"));
    else if(last < e21 && e9 < e21) out.set("Intraday_Trend", Obj::str("Bearish"));
  }
  return out;
}

inline std::string downtrend(const Obj &row) {
  if(text(row, "Intraday_Trend") == "Bearish") return truthy(row.get("Higher_Low")) ? "bottoming" : "strong";
  if(text(row, "Daily_Trend") == "Bearish" && text(row, "Collapse_Risk") == "High") return "strong";
  return "none";
}

inline std::string entry_mode(const Obj &row) {
  std::string t = downtrend(row);
  if(t == "strong") return BOTTOM;
  if(t == "bottoming") return SCALE_IN;
  return text(row, "Entry_Style") == "Full size" ? FULL : SCALE_IN;
}

inline bool bottom_confirmed(const Obj &row) {
  opt last = num(row, "Intraday_Last"), add = num(row, "Add_Price"), stop = num(row, "Stop_Exit");
  if(!last || !add || !stop) return false;
  return *stop < *last && *last <= *add && truthy(row.get("Higher_Low"));
}

inline std::string exit_mode(const Obj &row, double split_rr, double ladder_rr) {
  opt rr = num(row, "Reward_Risk");
  bool upside = text(row, "Direction") != "Bearish" && text(row, "Intraday_Trend") != "Bearish" && rr && *rr >= split_rr;
  if(!upside) return TARGET1;
  opt t4 = num(row, "Sell_Target_4");
  if(*rr >= ladder_rr && text(row, "Collapse_Risk") == "Low" && t4 && *t4) return LADDER;
  return SPLIT;
}

inline bool weakened(const Obj &row) { return text(row, "Intraday_Trend") == "Bearish"; }

inline std::vector<double> buy_levels(const Obj &row, const std::string &mode) {
  opt buy1 = num(row, "Buy_Start"), add = num(row, "Add_Price"), stop = num(row, "Stop_Exit");
  if(!buy1 || !add || !stop || !(*stop < *add && *add <= *buy1)) return {};
  if(mode == FULL) return {*px(buy1)};
  if(mode == BOTTOM) return {*px(add)};
  return {*px(buy1), *px(add), *px(opt(*add - 0.5 * (*add - *stop)))};
}

inline int target_count(const std::string &mode) { return mode == LADDER ? 4 : mode == SPLIT ? 2 : 1; }

inline std::vector<double> targets(const Obj &levels, const std::string &mode) {
  std::vector<double> out;
  for(int i = 1; i <= target_count(mode); i++) {
    opt t = num(levels, "Sell_Target_" + std::to_string(i));
    if(t) out.push_back(*px(t));
  }
  return out;
}

// ---- planner ----
inline const std::set<std::string> &STABLECOINS() {
  static const std::set<std::string> s = {"USDT", "USDC", "DAI", "PYUSD", "USDS", "FDUSD", "TUSD", "GUSD", "USDP", "EURC",
                                          "PAX", "RLUSD", "USD1", "USDE", "FRAX", "LUSD", "BUSD", "GYEN", "EUROC"};
  return s;
}
inline const std::set<std::string> &WRAPPED() {
  static const std::set<std::string> s = {"WBTC", "CBBTC", "TBTC", "WETH", "CBETH", "STETH", "WSTETH", "RETH", "LSETH", "METH", "MSOL",
                                          "JITOSOL", "BSOL", "CBSOL", "JUPSOL", "PAXG", "XAUT", "WAXL", "WCFG", "WLUNA", "WAMPL"};
  return s;
}

struct OrderIntent {
  std::string product, leg, side, order_type;
  double base_size = 0;
  std::string client_order_id;
  opt limit_price, stop_price;
  std::string purpose = "entry";
  Obj record() const {     // asdict(self)
    Obj o = Obj::new_dict();
    o.set("product", Obj::str(product)); o.set("leg", Obj::str(leg)); o.set("side", Obj::str(side));
    o.set("order_type", Obj::str(order_type)); o.set("base_size", Obj::number(base_size));
    o.set("client_order_id", Obj::str(client_order_id)); o.set("limit_price", obj(limit_price));
    o.set("stop_price", obj(stop_price)); o.set("purpose", Obj::str(purpose));
    return o;
  }
};

inline std::string fmt_size(double v) {
  std::string s = py::f(v, 8);
  while(!s.empty() && s.back() == '0') s.pop_back();
  if(!s.empty() && s.back() == '.') s.pop_back();
  return s;
}

inline int size_decimals(double price) {
  if(!price || price <= 0) return 8;
  int d = (int)std::ceil(std::log10(price * 1000));
  return std::max(0, std::min(8, d));
}
inline double size_step(double price) { return std::pow(10.0, -size_decimals(price)); }

inline double round_down(double qty, double step) {
  return qty > 0 ? py::round(std::floor(qty / step + 1e-9) * step, 10) : 0.0;
}

inline std::string sha1_hex(const std::string &s) {
  unsigned char h[SHA_DIGEST_LENGTH];
  SHA1((const unsigned char *)s.data(), s.size(), h);
  char b[64];
  for(int i = 0; i < SHA_DIGEST_LENGTH; i++) snprintf(b + 2 * i, 3, "%02x", h[i]);
  return std::string(b, 40);
}

// 'oca' + yymmdd + coin + leg: the same order always gets the same id, so a re-run can't duplicate it
inline std::string client_order_id(int64_t day, const std::string &product, const std::string &leg) {
  std::string up = product;
  for(auto &c : up) c = (char)toupper((unsigned char)c);
  std::string base = up.substr(0, up.find('-')), clean;
  for(char c : base) if(isupper((unsigned char)c) || isdigit((unsigned char)c)) clean += c;
  int y; unsigned m, d;
  clock::civil_from_days(day, y, m, d);
  char ymd[16];
  snprintf(ymd, sizeof(ymd), "%02d%02u%02u", y % 100, m, d);
  std::string cid = std::string("oca") + ymd + clean + leg;
  if(cid.size() > 64) cid = (std::string("oca") + ymd + sha1_hex(cid)).substr(0, 64);
  return cid;
}

inline std::string pyfloat_str(double v) { return py::repr(v); }    // str(float) in an f-string

// eligible: '' when the pick may be traded, else why it is skipped
inline std::string eligible(const Obj &row, const TradeSettings &s, bool weekend) {
  std::string product = text(row, "Product");
  for(auto &c : product) c = (char)toupper((unsigned char)c);
  std::string base = product.substr(0, product.find('-'));
  opt sc = num(row, "Day_Trade_Score");
  double score = sc && *sc ? *sc : 0;     // num(...) or 0
  opt rank = num(row, "Volume_Rank"), spread = num(row, "Spread_Pct");
  opt d0 = num(row, "Bid_Depth_2pct"), d1 = num(row, "Ask_Depth_2pct");
  if(std::find(s.symbol_denylist.begin(), s.symbol_denylist.end(), product) != s.symbol_denylist.end()) return "on the deny list";
  if(STABLECOINS().count(base) || WRAPPED().count(base)) return "stablecoin or wrapped token";
  if(weekend && !s.weekend_trading) return "weekend trading is off";
  const Obj *model = row.get("Model");
  if(score < s.min_day_trade_score && !(model && model->text() == "ai_trader")) return "day trade score " + py::f(score, 0) + " under " + py::f(s.min_day_trade_score, 0);
  if(!rank || *rank > s.max_volume_rank)
    return "not in the top " + std::to_string(s.max_volume_rank) + " by 24h volume" + (rank ? " (#" + py::f(*rank, 0) + ")" : "");
  if(!spread || *spread > s.max_spread_pct)
    return !spread ? "no order book" : "spread " + py::f(*spread, 2) + "% over " + s.str("max_spread_pct", s.max_spread_pct) + "%";
  if(!d0 || !d1 || std::min(*d0, *d1) < s.min_depth_usd) {
    if(!d0 || !d1) return "no order book";
    double m = *d1 < *d0 ? *d1 : *d0;
    return "book depth $" + py::comma(m, 0) + " under $" + py::comma(s.min_depth_usd, 0) + " within 2%";
  }
  if(text(row, "Direction") == "Bearish") return "direction is bearish";
  if(buy_levels(row, FULL).empty()) return "no buy / stop levels";
  if(s.min_target_net_pct > 0) {     // the fee floor (11/30): Target 1 must pay the round trip and leave min_target_net_pct
    opt bs = num(row, "Buy_Start"), t1 = num(row, "Sell_Target_1");
    double need = s.maker_fee_pct + s.taker_fee_pct + s.min_target_net_pct;
    if(!bs || !t1 || *bs <= 0) return "no Target 1 to check against the fees";
    double gain = 100 * (*t1 / *bs - 1);
    if(gain < need) return "Target 1 " + py::f(gain, 2) + "% over the buy, under the fees + edge " + py::f(need, 2) + "%";
  }
  return "";
}

inline double size_factor(const Obj &row) {
  opt f = num(row, "Size_Factor");
  if(f && *f && 0 < *f && *f <= 1) return *f;
  return truthy(row.get("Weekend")) ? 0.5 : 1.0;
}

inline double position_size(const std::vector<double> &levels, opt stop, const TradeSettings &s, double factor, double fee_pct, double step) {
  if(levels.empty() || !stop) return 0.0;
  py::Sum sum;
  for(double l : levels) sum.add(l);
  double avg = sum.value() / (double)levels.size();
  if(avg <= *stop || avg <= 0) return 0.0;
  double per_coin = (avg - *stop) + avg * fee_pct / 100;
  double a = s.max_risk_per_trade / per_coin, b = s.max_position_dollars / avg;
  double qty = (b < a ? b : a) * factor;
  return round_down(qty, step ? step : size_step(avg));
}

inline std::vector<double> split(double total, int parts, double step) {
  double each = round_down(total / parts, step);
  std::vector<double> chunks(parts, each);
  chunks[0] = std::strtod(py::g(total - each * (parts - 1), 10).c_str(), nullptr);
  return chunks;
}

inline std::vector<OrderIntent> entry_intents(const Obj &row, const std::string &mode, const TradeSettings &s, int64_t day, double fee_pct,
                                              double step_in) {
  std::string product = text(row, "Product");
  for(auto &c : product) c = (char)toupper((unsigned char)c);
  std::vector<double> levels = buy_levels(row, mode);
  opt stop = num(row, "Stop_Exit");
  double step = levels.empty() ? 0 : (step_in ? step_in : size_step(levels[0]));
  double factor = s.use_plan_size_factor ? size_factor(row) : 1.0;
  double total = position_size(levels, stop, s, factor, fee_pct, step);
  std::vector<OrderIntent> out;
  if(total <= 0) return out;
  std::vector<double> chunks = split(total, (int)levels.size(), step);
  for(size_t i = 0; i < levels.size(); i++) {
    double price = levels[i], qty = chunks[i];
    if(qty > 0 && qty * price >= s.min_order_dollars) {
      std::string leg = "b" + std::to_string(i + 1);
      OrderIntent o;
      o.product = product; o.leg = leg; o.side = "BUY"; o.order_type = "LIMIT"; o.base_size = qty;
      o.client_order_id = client_order_id(day, product, leg); o.limit_price = price;
      out.push_back(o);
    }
  }
  return out;
}

inline std::vector<OrderIntent> exit_intents(const std::string &product, double qty, const Obj &levels, const std::string &mode, int64_t day,
                                             long long version, opt stop_price, double min_order_dollars, opt cap, double step,
                                             int first) {
  opt stop = stop_price ? stop_price : num(levels, "Stop_Exit");
  std::vector<double> all = targets(levels, mode), tgts;
  int from = std::max(1, first) - 1;
  for(size_t i = (size_t)from; i < all.size(); i++) tgts.push_back(all[i]);
  std::vector<OrderIntent> out;
  if(qty <= 0 || tgts.empty() || !stop) return out;
  if(cap) { double c = *px(cap); for(auto &t : tgts) t = c < t ? c : t; }     // min(t, px(cap))
  while(tgts.size() > 1 && qty * tgts[0] / (double)tgts.size() < min_order_dollars) tgts.pop_back();
  std::vector<double> chunks = split(qty, (int)tgts.size(), step ? step : size_step(tgts[0]));
  for(size_t k = 0; k < tgts.size(); k++) {
    int i = std::max(1, first) + (int)k;
    OrderIntent o;
    o.product = product; o.leg = "x" + std::to_string(i); o.side = "SELL"; o.order_type = "BRACKET"; o.base_size = chunks[k];
    o.client_order_id = client_order_id(day, product, "x" + std::to_string(i) + "v" + std::to_string(version));
    o.limit_price = px(opt(tgts[k])); o.stop_price = px(stop); o.purpose = "exit";
    out.push_back(o);
  }
  return out;
}

inline OrderIntent flatten_intent(const std::string &product, double qty, int64_t day, long long version) {
  OrderIntent o;
  o.product = product; o.leg = "fl"; o.side = "SELL"; o.order_type = "MARKET"; o.base_size = qty;
  o.client_order_id = client_order_id(day, product, "flv" + std::to_string(version)); o.purpose = "flatten";
  return o;
}

// ---- risk ----
inline int hhmm(const std::string &t) { return clock::parse_hhmm(t); }
inline int minute_of(int64_t now) { return clock::to_et(now).minute_of_day(); }
inline int second_of_day(int64_t now) { clock::Local l = clock::to_et(now); return l.hour * 3600 + l.minute * 60 + l.second; }
// now.time() >= hhmm(t): compares to the second
inline bool at_or_after(int64_t now, const std::string &t) { return second_of_day(now) >= hhmm(t) * 60; }
inline bool in_window(int64_t now, const std::string &start, const std::string &end) {
  int s = second_of_day(now);
  return hhmm(start) * 60 <= s && s < hhmm(end) * 60;
}

// in_peak_window: 1 inside, 0 outside, -1 when the plan has no window
inline int in_peak_window(int64_t now, const Obj *start_how, const Obj *end_how, long long pad) {
  opt s0 = num(start_how), e0 = num(end_how);
  if(!s0 || !e0) return -1;
  int how = clock::hour_of_week(now), s = (int)*s0, e = (int)*e0;
  if(pad > 0 && s != e) {
    if(((e - s) % 168 + 168) % 168 + 2 * pad >= 168) return 1;
    s = (int)(((s - pad) % 168 + 168) % 168); e = (int)(((e + pad) % 168 + 168) % 168);
  }
  return (s < e ? (s <= how && how < e) : (how >= s || how < e)) ? 1 : 0;
}

inline std::vector<std::string> check_entry(const std::vector<OrderIntent> &intents, const Obj &row, DayState &st, const TradeSettings &s,
                                            const double *cash, const std::map<std::string, double> &prices, double fee_pct,
                                            bool reentry = false) {   // reentry: an AI entry placed again at its plan's new buy
  std::vector<std::string> r;
  if(intents.empty()) return {"position size rounds to nothing"};
  std::string product = intents[0].product;
  py::Sum cs;
  for(auto &i : intents) cs.add(i.base_size * (i.limit_price ? *i.limit_price : 0));
  double cost = cs.value();
  if(st.products_traded().count(product) && !reentry) r.push_back("already traded today");
  std::set<std::string> busy;
  for(auto &h : st.held()) busy.insert(h.first);
  for(Obj *o : st.open_orders("", "entry")) busy.insert((*o)["product"].text());
  if((long long)busy.size() >= s.max_open_positions) r.push_back(std::to_string(s.max_open_positions) + " positions already open or working");
  if(st.placed + (long long)intents.size() > s.max_orders_per_day) r.push_back("would pass " + std::to_string(s.max_orders_per_day) + " orders today");
  if(cost > s.max_position_dollars + 0.01) r.push_back("cost " + py::f(cost, 2) + " over the " + py::f(s.max_position_dollars, 2) + " position limit");
  double cap = s.max_total_exposure;
  if(st.have_start_cash && !st.start_cash.is_none()) { double sc = st.start_cash.num(); cap = sc < cap ? sc : cap; }
  if(st.exposure(prices) + cost > cap + 0.01) r.push_back("exposure would pass " + py::f(cap, 2));
  if(cash && cost * (1 + fee_pct / 100) > *cash + 0.01)
    r.push_back("cost " + py::f(cost, 2) + " plus fees over the cash available " + py::f(*cash, 2));
  auto it = prices.find(product);
  double last = it != prices.end() ? it->second : 0;
  double top = 0;
  for(size_t k = 0; k < intents.size(); k++) { double v = intents[k].limit_price ? *intents[k].limit_price : 0; if(k == 0 || v > top) top = v; }
  if(last && top > last * (1 + s.max_limit_drift_pct / 100))
    r.push_back("buy limit " + py::g(top, 6) + " is more than " + s.str("max_limit_drift_pct", s.max_limit_drift_pct) + "% above the last price " + py::g(last, 6));
  opt stop = num(row, "Stop_Exit");
  if(last && stop && *stop && last <= *stop) r.push_back("the last price " + py::g(last, 6) + " is at or under the stop " + py::g(*stop, 6));
  return r;
}

inline std::string auto_trip_reason(DayState &st, const TradeSettings &s, const std::map<std::string, double> &prices,
                                    const std::map<std::string, double> *positions) {
  double pnl = st.day_pnl(prices);
  if(pnl <= -std::fabs(s.max_daily_loss)) return "daily loss " + py::f(pnl, 2) + " reached the " + py::f(s.max_daily_loss, 2) + " limit";
  if(st.error_streak >= s.max_api_errors) return std::to_string(st.error_streak) + " broker errors in a row";
  if(positions)
    for(auto &h : st.held()) {
      auto it = positions->find(h.first);
      double have = it != positions->end() ? it->second : 0.0, q = h.second->qty();
      if(have + 1e-9 * std::max(1.0, q) < q * (1 - 1e-6))
        return "position mismatch: the ledger holds " + py::g(q, 8) + " " + h.first + ", the account shows " + py::g(have, 8);
    }
  return "";
}

// $OCA_DATA/trading/KILL: while it exists no new orders are placed. Cleared only by hand.
// live: $OCA_DATA/trading/KILL_live (automate/kill_all_oca.sh, the live-only master switch), checked as well by the
// live and live_preview units; "" for the other modes. kill / unkill / trip work on `path` only.
struct KillSwitch {
  std::string path;
  std::string live;
  bool live_tripped() const { return !live.empty() && std::filesystem::exists(live); }
  bool tripped() const { return std::filesystem::exists(path) || live_tripped() || trading_disabled(); }
  std::string reason() const {
    std::string file = std::filesystem::exists(path) ? path : live_tripped() ? live : "";
    if(file.empty()) return tripped() ? std::string(TRADING_DISABLED_ENV) + " is set" : "";
    std::string pre = file == live ? "KILL_live: " : "";
    try {
      std::ifstream in(file);
      std::stringstream ss;
      ss << in.rdbuf();
      Obj d = py::loads(ss.str());
      const Obj *r = d.get("reason"), *t = d.get("time");
      return pre + (r ? r->pystr() : "?") + " (at " + (t ? t->pystr() : "?") + ")";
    } catch(...) { return pre + "kill file present"; }
  }
  void trip(const std::string &why, int64_t now) const {
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    if(std::filesystem::exists(path)) return;
    Obj d = Obj::new_dict();
    d.set("reason", Obj::str(why)); d.set("time", Obj::str(Ledger::iso_et(now)));
    std::ofstream f(path);
    f << d.dumps() << "\n";
  }
  std::string clear() const {
    if(!std::filesystem::exists(path)) return "";
    std::string r = reason();
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return r;
  }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_PLANNER_H__
