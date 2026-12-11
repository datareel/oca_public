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
// daytrade.h: the day trade top 10 (oca_public python/oca_cip/daytrade.py's twin): run-up and dip percentiles
// from the coin's busy US Eastern days, the levels of every 24 hour block, the day trade score with its collapse
// warnings, the plan (buy, add, stop, four targets), the entry style, the exit rules, and the list itself.
// Long only (Coinbase spot). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CIP_DAYTRADE_H__
#define __OCA_CIP_DAYTRADE_H__

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

#include "indicators.h"
#include "peak.h"
#include "py_fmt.h"
#include "signals.h"

namespace oca {
namespace cip {

const char *const BTC = "BTC-USD";

// One analyzed coin: the row (the dict pipeline.analyze_coin returns) and what is not a CSV column
struct Coin {
  Row r;
  PeakStatus status;
  std::vector<std::pair<int, int>> windows;   // (start_how, hours)
  std::vector<Row> blocks;
  std::vector<std::string> warnings, exit_rules;
  std::vector<std::pair<int64_t, double>> closes;   // the last 48 hourly closes (the card's price chart)
  bool has_book = false;
};

inline Value F_or_none(const opt &o) { return o ? Value::number(*o) : Value::null(); }

// daily_profile: run-up and dip percentiles from the day's open, complete days only (the dict, or empty)
inline Row daily_profile(const Daily &daily, int lookback) {
  std::vector<size_t> d;
  for(size_t i = 0; i < daily.size(); i++) if(daily.bars[i] >= 20) d.push_back(i);
  if(!d.empty() && daily.size() && d.back() == daily.size() - 1) d.pop_back();     // today is not done yet
  if((int)d.size() > lookback) d.erase(d.begin(), d.end() - lookback);
  std::vector<size_t> k;
  for(size_t i : d) if(daily.open[i] > 0 && daily.high[i] >= daily.low[i]) k.push_back(i);
  Row out;
  if(k.empty()) return out;
  Series dollar;
  for(size_t i : k) dollar.push_back(daily.close[i] * daily.volume[i]);
  Series avg20 = pd::shift(pd::rolling_mean(dollar, 20, 5), 1);
  std::vector<size_t> busy;
  for(size_t j = 0; j < k.size(); j++) if(dollar[j] >= 1.3 * avg20[j]) busy.push_back(k[j]);
  const std::vector<size_t> &sample = busy.size() >= 8 ? busy : k;
  Series runup, dip;
  for(size_t i : sample) {
    double ru = daily.high[i] / daily.open[i] - 1, dp = 1 - daily.low[i] / daily.open[i];
    runup.push_back(pd::isna(ru) ? ru : (ru < 0 ? 0.0 : ru));
    dip.push_back(pd::isna(dp) ? dp : (dp < 0 ? 0.0 : dp));
  }
  for(int p : {50, 70, 85, 95}) out["Runup_P" + std::to_string(p)] = num(pd::quantile(runup, p / 100.0));
  for(int p : {40, 75, 90}) out["Dip_P" + std::to_string(p)] = num(pd::quantile(dip, p / 100.0));
  out["Profile_Days"] = integer((long long)sample.size());
  out["Profile_Busy_Days"] = boolean(busy.size() >= 8);
  return out;
}

struct Block { const char *name; int a, b; };
inline const std::vector<Block> &BLOCKS() {
  static const std::vector<Block> v = {{"Asia", 0, 4}, {"Europe", 4, 9}, {"US", 9, 16}, {"US evening", 16, 20}, {"Asia evening", 20, 24}};
  return v;
}

// block_levels: entry and exit levels for each block of the day from the coin's behavior in it
inline std::vector<Row> block_levels(const Frame &h, double ref, bool weekend, int lookback) {
  std::vector<Row> out;
  if(!h.size() || !ref) return out;
  for(auto &bl : BLOCKS()) {
    // groupby the US Eastern date of the bars in the block: Open first, High max, Low min, Bars size
    std::map<int64_t, std::vector<size_t>> g;
    for(size_t i = 0; i < h.size(); i++) {
      int hr = clock::to_et(h.time[i]).hour;
      if(hr >= bl.a && hr < bl.b) g[h.et_day(i)].push_back(i);
    }
    struct D { int64_t day; double open, high, low; };
    std::vector<D> days;
    for(auto &kv : g) {
      double o = NaN, hi = NaN, lo = NaN;
      for(size_t i : kv.second) {
        if(pd::isna(o) && !pd::isna(h.open[i])) o = h.open[i];
        if(!pd::isna(h.high[i]) && (pd::isna(hi) || h.high[i] > hi)) hi = h.high[i];
        if(!pd::isna(h.low[i]) && (pd::isna(lo) || h.low[i] < lo)) lo = h.low[i];
      }
      if((long long)kv.second.size() >= bl.b - bl.a && o > 0) days.push_back({kv.first, o, hi, lo});
    }
    if((int)days.size() > lookback) days.erase(days.begin(), days.end() - lookback);
    std::vector<D> same;
    for(auto &d : days) if((clock::weekday_of_days(d.day) >= 5) == weekend) same.push_back(d);
    if(same.size() >= 6) days = same;
    Row r;
    r["Block"] = str(bl.name); r["Start"] = integer(bl.a); r["End"] = integer(bl.b);
    if(days.size() < 5) { r["Block_Days"] = integer((long long)days.size()); out.push_back(r); continue; }
    Series runup, dip;
    for(auto &d : days) {
      double ru = d.high / d.open - 1, dp = 1 - d.low / d.open;
      runup.push_back(pd::isna(ru) ? ru : (ru < 0 ? 0.0 : ru));
      dip.push_back(pd::isna(dp) ? dp : (dp < 0 ? 0.0 : dp));
    }
    double q40 = pd::quantile(dip, .4), q90 = pd::quantile(dip, .9), r50 = pd::quantile(runup, .5), r80 = pd::quantile(runup, .8);
    double buy = ref * (1 - q40);
    double a = ref * (1 - q90), b = buy * 0.995;
    double stop = b < a ? b : a;                                    // min(a, b)
    double s1a = ref * (1 + r50), s1b = buy * 1.005;
    double sell1 = s1b > s1a ? s1b : s1a;                           // max(a, b)
    double s2a = ref * (1 + r80), s2b = sell1 * 1.003;
    double sell2 = s2b > s2a ? s2b : s2a;
    r["Buy"] = num(px(buy)); r["Stop"] = num(px(stop)); r["Sell_1"] = num(px(sell1)); r["Sell_2"] = num(px(sell2));
    r["Dip_P40"] = num(py::round(q40, 4)); r["Dip_P90"] = num(py::round(q90, 4));
    r["Runup_P50"] = num(py::round(r50, 4)); r["Runup_P80"] = num(py::round(r80, 4));
    r["Block_Days"] = integer((long long)days.size());
    out.push_back(r);
  }
  return out;
}

// day_segments: the coin's peak windows that fall on a day, as (start hour, end hour) runs
inline std::vector<std::pair<int, int>> day_segments(const std::vector<std::pair<int, int>> &windows, int64_t day) {
  int base = clock::weekday_of_days(day) * 24;
  std::vector<bool> hot(24, false);
  for(auto &w : windows)
    for(int k = 0; k < w.second; k++) {
      int how = (w.first + k) % 168;
      if(base <= how && how < base + 24) hot[how - base] = true;
    }
  std::vector<std::pair<int, int>> runs;
  int begin = -1;
  for(int hh = 0; hh < 25; hh++) {
    bool on = hh < 24 && hot[hh];
    if(on && begin < 0) begin = hh;
    else if(!on && begin >= 0) { runs.push_back({begin, hh}); begin = -1; }
  }
  return runs;
}

inline std::string window_text(const PeakStatus &s) {
  if(s.state == "in") return "now until " + s.window.end + " ET (" + std::to_string(s.hours_left) + "h left)";
  if(s.state == "next")
    return s.window.start + " - " + (s.window.end.size() > 4 ? s.window.end.substr(4) : std::string("")) + " ET (in " +
           std::to_string(s.hours_until) + "h)";
  return "";
}

// daytrade._steps: float points
inline double dsteps(const opt &v, const std::vector<std::pair<double, double>> &st) {
  if(!v) return 0.0;
  for(auto &s : st) if(*v >= s.first) return s.second;
  return 0.0;
}

inline double liquidity_points(const Row &r) {
  opt spread = F(r.get("Spread_Pct"));
  const Value *bd = r.get("Bid_Depth_2pct");
  bool have = bd && bd->kind != Value::NUL;
  opt depth;
  if(have) {
    double a = or0(F(bd)), b = or0(F(r.get("Ask_Depth_2pct")));
    depth = b < a ? b : a;
  }
  if(!spread || !depth) return dsteps(F(r.get("Quote_Volume_24h")), {{100e6, 10}, {25e6, 7}, {5e6, 4}});
  double sp = *spread, dp = *depth;
  return (sp <= 0.05 ? 5.0 : sp <= 0.2 ? 3.0 : sp <= 0.5 ? 1.0 : 0.0) + (dp >= 250000 ? 5.0 : dp >= 50000 ? 3.0 : dp >= 10000 ? 1.0 : 0.0);
}

// score: the day trade score parts and collapse warnings (into r; the warnings list into warnings)
inline Row dt_score(const Row &r, const PeakStatus &status, const Settings &st, const Row &market,
                    std::vector<std::string> *warnings_out = nullptr) {
  const std::string &state = status.state;
  int until = status.state == "next" ? status.hours_until : 999;
  opt change_4h = F(r.get("Change_4h")), vol_chg = F(r.get("Volume_Change_24h"));
  Row parts;
  parts["DT_Move"] = num(dsteps(F(r.get("Runup_P70")), {{0.10, 25}, {0.07, 20}, {0.05, 14}, {0.03, 8}, {0, 3}}));
  parts["DT_Volume"] = num(dsteps(F(r.get("RVOL")), {{4, 15}, {2.5, 12}, {1.8, 9}, {1.3, 5}}));
  parts["DT_Momentum"] = num(change_4h && *change_4h && *change_4h > 0 ? dsteps(change_4h, {{0.05, 15}, {0.02, 10}, {0.000001, 5}})
                                                                       : dsteps(F(r.get("Close_Location")), {{0.8, 8}, {0.6, 4}}));
  parts["DT_Peak"] = num(state == "in" ? 15.0 : state == "next" && until <= st.peak_soon_hours ? 12.0 : state == "next" && until <= 6 ? 6.0 : 0.0);
  parts["DT_Setup"] = num(r.s("Side") == "Long" ? py::round(10 * or0(F(r.get("Setup_Score"))) / 40, 1) : 0.0);
  parts["DT_Liquidity"] = num(liquidity_points(r));
  const Value *nl = r.get("New_Listing");
  bool new_listing = nl && ((nl->kind == Value::BOOL && nl->b) || (nl->kind == Value::INT && nl->i));
  parts["DT_Catalyst"] = num(new_listing ? 10.0 : vol_chg && *vol_chg >= 1.0 ? 6.0 : 0.0);

  std::vector<std::string> warnings;
  long long penalty = 0;
  opt rsi = F(r.get("RSI_14"));
  if(rsi && *rsi >= 85) { warnings.push_back("Overbought (hourly RSI " + py::f(*rsi, 0) + "): it can reverse fast; take profits early"); penalty += 8; }
  opt adr = F(r.get("ADR_Pct")), move = F(r.get("Change_24h"));
  if(move && adr && *adr && *move >= 2 * *adr) {
    warnings.push_back("Up " + py::pct(*move, 0, true) + " in 24h, more than two average days: pump-and-fade risk, do not chase");
    penalty += 8;
  }
  if(r.s("Daily_Trend") == "Bearish") { warnings.push_back("The daily trend is bearish: only a quick bounce trade, no holding"); penalty += 10; }
  opt spread = F(r.get("Spread_Pct"));
  if(spread && *spread > st.max_spread_pct) {
    warnings.push_back("Wide spread (" + py::f(*spread, 2) + "%): use limit orders only; the spread eats the edge");
    penalty += 8;
  }
  const Value *depth = r.get("Bid_Depth_2pct");
  if(depth && depth->kind != Value::NUL) {
    double a = or0(F(depth)), b = or0(F(r.get("Ask_Depth_2pct")));
    if((b < a ? b : a) < st.min_depth_usd) {
      warnings.push_back("Thin book (under $" + py::comma(st.min_depth_usd, 0) + " within 2% of the price): size down, a market order will slip");
      penalty += 15;
    }
  }
  opt btc = F(market.get("BTC_Change_24h"));
  if(btc && *btc <= -0.05 && r.s("Product") != BTC) {
    warnings.push_back("BTC is down " + py::pct(*btc, 1) + " in 24h: alts usually fall harder in a BTC sell-off");
    penalty += 10;
  }
  std::vector<Value> pv;
  for(auto &kv : parts.kv) pv.push_back(kv.second);
  double sum = py::sum(pv).as_float() - (double)penalty;
  double total = 0.0 > sum ? 0.0 : sum;     // max(0.0, x): x unless 0.0 is bigger... max returns the first of equals
  if(!(sum > 0.0)) total = 0.0;
  std::string risk = penalty >= 15 || warnings.size() >= 2 ? "High" : !warnings.empty() ? "Moderate" : "Low";
  Row out;
  out["Day_Trade_Score"] = num(py::round(total, 1));
  out["DT_Penalty"] = num((double)penalty);
  for(auto &kv : parts.kv) out[kv.first] = kv.second;
  out["Collapse_Risk"] = str(risk);
  if(warnings_out) *warnings_out = warnings;
  return out;
}

inline Row entry_style(const Row &row, const Row &plan) {
  opt buy1 = F(plan.get("Buy_Start")), add = F(plan.get("Add_Price")), stop = F(plan.get("Stop_Exit"));
  Row o;
  if(!buy1) { o["Entry_Style"] = str(""); o["Entry_Style_Note"] = str(""); return o; }
  double score = or0(F(row.get("Day_Trade_Score")));
  opt rr = F(row.get("Reward_Risk"));
  bool full = row.s("Collapse_Risk") == "Low" && score >= 55 && row.s("Daily_Trend") != "Bearish" && (!rr || *rr >= 1.5);
  if(full) {
    o["Entry_Style"] = str("Full size");
    o["Entry_Style_Note"] = str("High-conviction bounce: take your full planned size at " + pstr(buy1) +
                                " in one entry, not a scale-in. If it loses " + pstr(stop) +
                                " exit in full and only re-enter lower on a fresh bounce - never add to a loser.");
    return o;
  }
  o["Entry_Style"] = str("Scale in");
  o["Entry_Style_Note"] = str("Uncertain bounce: scale in. Buy about a third at " + pstr(buy1) + ", add about a third at " +
                              pstr(add) + ", keep a third for a flush toward " + pstr(stop) +
                              ". A small size chunked down lowers your cost per coin - not averaging down a full position - and "
                              "the whole position still exits at " + pstr(stop) + ".");
  return o;
}

inline double pymin(double a, double b) { return b < a ? b : a; }
inline double pymax(double a, double b) { return b > a ? b : a; }

// plan: buy, add, stop, the four targets, the entry style (into a dict; empty when there is nothing to plan)
inline Row dt_plan(const Row &row) {
  opt p0o = F(row.get("Reference_Price"));
  if(!p0o || !*p0o) p0o = F(row.get("Close"));
  Row out;
  if(!p0o || !*p0o || !row.get("Runup_P70")) return out;
  double p0 = *p0o;
  auto get = [&](const char *k) { double v = or0(F(row.get(k))); return pymax(v, 0.0); };
  double atr = or0(F(row.get("ADR_Pct"))) * p0 / 2;
  if(!atr) atr = or0(F(row.get("ATR_14"))) * 4;
  double buy1 = p0 * (1 - get("Dip_P40"));
  double add = pymin(p0 * (1 - get("Dip_P75")), buy1 - 0.1 * atr);
  double stop = pymin(p0 * (1 - get("Dip_P90")), add - 0.25 * atr);
  double t[4];
  int ps[4] = {50, 70, 85, 95};
  for(int i = 0; i < 4; i++) t[i] = p0 * (1 + get(("Runup_P" + std::to_string(ps[i])).c_str()));
  t[0] = pymax(t[0], buy1 + 0.25 * atr);
  for(int i = 1; i < 4; i++) t[i] = pymax(t[i], t[i - 1] + 0.1 * atr);
  double avg = (buy1 + add) / 2;
  stop = pymax(stop, p0 * 0.01);
  std::vector<double> res;
  for(const Value *v : {row.get("High_7d"), row.get("High_30d")}) {
    opt x = F(v);
    if(x && *x && t[0] < *x && *x < t[3]) res.push_back(*x);
  }
  std::stable_sort(res.begin(), res.end());
  out["Reference_Price"] = num(px(p0)); out["Buy_Start"] = num(px(buy1)); out["Add_Price"] = num(px(add));
  out["Stop_Exit"] = num(px(stop)); out["Average_Entry"] = num(px(avg));
  for(int i = 0; i < 4; i++) out["Sell_Target_" + std::to_string(i + 1)] = num(px(t[i]));
  out["Gain_To_Peak_Pct"] = num(py::round(t[3] / buy1 - 1, 4));
  out["Gain_To_T2_From_Average_Pct"] = num(py::round(t[1] / avg - 1, 4));
  out["Risk_From_Average_Pct"] = num(py::round(1 - stop / avg, 4));
  out["Resistance"] = num(res.empty() ? NaN : px(res[0]));
  double risk = avg - stop;
  out["Reward_Risk"] = num(risk > 0 ? py::round((t[1] - avg) / risk, 2) : NaN);
  Row merged = row;
  for(auto &kv : out.kv) merged[kv.first] = kv.second;
  Row es = entry_style(merged, out);
  for(auto &kv : es.kv) out[kv.first] = kv.second;
  return out;
}

inline std::string day_label(int64_t day) {     // f"{day:%a %b} {day.day}"
  static const char *wd[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
  static const char *mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  int y; unsigned m, d;
  clock::civil_from_days(day, y, m, d);
  return std::string(wd[clock::weekday_of_days(day)]) + " " + mo[m - 1] + " " + std::to_string(d);
}

inline std::vector<std::string> exit_rules(const Row &row, int64_t day, const std::string &flatten, bool weekend, double weekend_size) {
  std::vector<std::string> rules;
  rules.push_back("EXIT the whole position if it trades below " + pstr(row.get("Stop_Exit")) + " - never add below it: " +
                  pstr(row.get("Add_Price")) + " is the lowest cost-remediation add; past the stop the trade is wrong, not cheaper.");
  rules.push_back("After Target 2 (" + pstr(row.get("Sell_Target_2")) + ") move the stop up to your blended cost (" +
                  pstr(row.get("Average_Entry")) + "): never let a winner turn into a loss.");
  if(or0(F(row.get("Resistance")))) rules.push_back("Expect sellers near " + pstr(row.get("Resistance")) + " (recent high): take profits into it.");
  if(!row.s("Entry_Window").empty()) rules.push_back("Enter only in its peak hours: " + row.s("Entry_Window") + ".");
  rules.push_back("It is a day trade: be out by " + flatten + " ET on " + day_label(day) + ", win or lose.");
  if(weekend) rules.push_back("Weekend: thinner books - trade " + py::pct(weekend_size, 0) + " of your normal size.");
  return rules;
}

// The order book a day trade candidate gets (Coinbase only): spread %, USD depth within 2% each side
using BookFn = std::function<bool(const std::string &product, Row &book, std::string &err)>;

struct DayTradeList {
  std::vector<Coin> keep;
  int64_t day = 0;
  std::string label;
  bool weekend = false;
};

inline DayTradeList build(const std::vector<Coin> &rows, const BookFn &book_fn, const Settings &st, int64_t now, const Row &market,
                          const std::function<void(const std::string &)> &warn) {
  DayTradeList out;
  clock::TradingDay td = clock::plan_day(now, clock::parse_hhmm(st.flatten_time));
  out.day = td.days; out.label = td.label; out.weekend = td.weekend;
  std::vector<Coin> pool;
  for(auto c : rows) {
    if(!F(c.r.get("Runup_P70"))) continue;
    c.r["Reference_Price"] = F_or_none(F(c.r.get("Close")));
    c.r["First_Score"] = *dt_score(c.r, c.status, st, market).get("Day_Trade_Score");
    pool.push_back(c);
  }
  std::stable_sort(pool.begin(), pool.end(), [](const Coin &a, const Coin &b) {
    double x = a.r.f("First_Score"), y = b.r.f("First_Score");
    if(x != y) return -x < -y;
    return a.r.s("Product") < b.r.s("Product");
  });
  size_t cap = (size_t)std::max(st.daytrade_top * 2, st.daytrade_top);
  if(pool.size() > cap) pool.resize(cap);
  for(auto &c : pool) {
    if(st.book && book_fn) {
      Row b;
      std::string err;
      if(book_fn(c.r.s("Product"), b, err)) {
        c.r["Spread_Pct"] = F_or_none(F(b.get("spread_pct")));
        c.r["Bid_Depth_2pct"] = F_or_none(F(b.get("bid_depth_2pct_usd")));
        c.r["Ask_Depth_2pct"] = F_or_none(F(b.get("ask_depth_2pct_usd")));
        c.has_book = true;
      } else warn(c.r.s("Product") + ": no order book: " + err);
    }
    c.r["Entry_Window"] = str(window_text(c.status));
    Row s = dt_score(c.r, c.status, st, market, &c.warnings);
    for(auto &kv : s.kv) c.r[kv.first] = kv.second;
    c.r["Warnings"] = Value::null();            // a list in Python: kept in c.warnings, the key keeps its place
    Row p = dt_plan(c.r);
    for(auto &kv : p.kv) c.r[kv.first] = kv.second;
    bool has_buy = F(c.r.get("Buy_Start")) || (c.r.get("Buy_Start") && c.r.get("Buy_Start")->is_nan());
    c.exit_rules = has_buy ? exit_rules(c.r, out.day, st.flatten_time, out.weekend, st.weekend_size) : std::vector<std::string>();
    c.r["Exit_Rules"] = Value::null();
  }
  for(auto &c : pool) {
    const Value *b = c.r.get("Buy_Start");
    bool truthy = b && b->kind == Value::FLOAT && b->f != 0;
    if(truthy && c.r.f("Day_Trade_Score") >= st.daytrade_min_score) out.keep.push_back(c);
  }
  std::stable_sort(out.keep.begin(), out.keep.end(), [](const Coin &a, const Coin &b) {
    double x = a.r.f("Day_Trade_Score"), y = b.r.f("Day_Trade_Score");
    if(x != y) return -x < -y;
    return a.r.s("Product") < b.r.s("Product");
  });
  if((int)out.keep.size() > st.daytrade_top) out.keep.resize(st.daytrade_top);
  int rank = 1;
  for(auto &c : out.keep) {
    c.r["DT_Rank"] = integer(rank++);
    c.r["Trading_Day"] = str(clock::day_string(out.day));
    auto peak = day_segments(c.windows, out.day);
    for(auto &b : c.blocks) {
      long long s0 = b.get("Start")->i, e0 = b.get("End")->i;
      bool in = false;
      for(auto &p : peak) if(p.first < e0 && p.second > s0) in = true;
      b["In_Peak"] = boolean(in);
    }
    c.r["Weekend"] = boolean(out.weekend);
    c.r["Size_Factor"] = num(out.weekend ? st.weekend_size : 1.0);
  }
  return out;
}

inline const std::vector<std::string> &CSV_COLUMNS() {
  static const std::vector<std::string> v = {
      "DT_Rank", "Trading_Day", "Product", "Symbol", "Name", "Day_Trade_Score", "Collapse_Risk", "Reference_Price", "Entry_Style",
      "Entry_Style_Note", "Buy_Start", "Add_Price", "Stop_Exit", "Average_Entry", "Sell_Target_1", "Sell_Target_2", "Sell_Target_3",
      "Sell_Target_4", "Gain_To_Peak_Pct", "Gain_To_T2_From_Average_Pct", "Risk_From_Average_Pct", "Reward_Risk", "Resistance",
      "Warnings", "Exit_Rules", "Entry_Window", "Peak_State", "Peak_Start_How", "Peak_End_How", "Peak_Hours_Left",
      "Peak_Hours_Until", "Weekend", "Size_Factor", "Close", "Change_1h", "Change_4h", "Change_24h", "RVOL", "Quote_Volume_24h",
      "Volume_Rank", "ATR_Pct", "ADR_Pct", "RSI_14", "Spread_Pct", "Bid_Depth_2pct", "Ask_Depth_2pct", "Runup_P50", "Runup_P70",
      "Runup_P85", "Runup_P95", "Dip_P40", "Dip_P75", "Dip_P90", "Profile_Days", "Reasons", "DT_Move", "DT_Volume", "DT_Momentum",
      "DT_Peak", "DT_Setup", "DT_Liquidity", "DT_Catalyst", "DT_Penalty", "Direction", "Daily_Trend", "ATR_14", "Candles_Source"};
  return v;
}

inline const std::vector<std::string> &BLOCK_COLUMNS() {
  static const std::vector<std::string> v = {"DT_Rank", "Trading_Day", "Product", "Block", "Start", "End", "In_Peak", "Buy", "Stop",
                                             "Sell_1", "Sell_2", "Dip_P40", "Dip_P90", "Runup_P50", "Runup_P80", "Block_Days"};
  return v;
}

inline std::string join(const std::vector<std::string> &v, const std::string &sep) {
  std::string o;
  for(size_t i = 0; i < v.size(); i++) o += (i ? sep : "") + v[i];
  return o;
}

// to_frame: the CSV rows (lists joined with '; ', the peak window flattened); a key a pick does not have is null
inline std::vector<Row> to_frame(const std::vector<Coin> &keep) {
  std::vector<Row> rows;
  for(auto &c : keep) {
    Row flat = c.r;
    flat["Warnings"] = str(join(c.warnings, "; "));
    flat["Exit_Rules"] = str(join(c.exit_rules, "; "));
    flat["Peak_State"] = str(c.status.state);
    bool hw = c.status.state != "none";
    flat["Peak_Start_How"] = hw ? integer(c.status.window.start_how) : Value::null();
    flat["Peak_End_How"] = hw ? integer(c.status.window.end_how) : Value::null();
    flat["Peak_Hours_Left"] = c.status.state == "in" ? integer(c.status.hours_left) : Value::null();
    flat["Peak_Hours_Until"] = c.status.state == "next" ? integer(c.status.hours_until) : Value::null();
    rows.push_back(py::ordered(flat, CSV_COLUMNS()));
  }
  return rows;
}

inline std::vector<Row> blocks_frame(const std::vector<Coin> &keep) {
  std::vector<Row> rows;
  for(auto &c : keep)
    for(auto &b : c.blocks) {
      Row r;
      r["DT_Rank"] = *c.r.get("DT_Rank"); r["Trading_Day"] = *c.r.get("Trading_Day"); r["Product"] = *c.r.get("Product");
      for(auto &kv : b.kv) r[kv.first] = kv.second;
      rows.push_back(py::ordered(r, BLOCK_COLUMNS()));
    }
  return rows;
}

}  // namespace cip
}  // namespace oca

#endif  // __OCA_CIP_DAYTRADE_H__
