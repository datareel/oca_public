// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/18/2026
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
// signals.h: coins in play (oca_public python/oca_cip/signals.py's twin): one coin's activity and setup measures
// from its hourly bars, the CIP score (activity up to 60, setup in the coin's direction up to 40), the direction,
// the swing plan and the reasons in plain words. A row is an ordered dict of Python-typed values (py::Row) so the
// CSV columns, their order and their types (int, float, bool, str) are what pandas writes. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CIP_SIGNALS_H__
#define __OCA_CIP_SIGNALS_H__

#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "indicators.h"
#include "model_settings.h"
#include "peak.h"
#include "py_fmt.h"
#include "py_json.h"

namespace oca {
namespace cip {

using py::Row;
using py::Value;
using opt = std::optional<double>;

// The CIP settings (config.py Settings: the same names and defaults)
struct Settings {
  std::string source = "auto";
  std::vector<std::string> quotes = {"USD"};
  double min_quote_volume = 1000000;
  double min_price = 0.0;
  bool include_stablecoins = false;
  int candidates = 40;
  std::vector<std::string> always = {"BTC-USD", "ETH-USD"};
  int hourly_days = 30, min_bars = 200, fresh_bars = 6, breakout_hours = 168;
  double min_score = 50.0;
  int daytrade_top = 10;
  double daytrade_min_score = 30.0;
  int daytrade_lookback = 30;
  double peak_threshold = 1.2;
  int peak_soon_hours = 2;
  double max_spread_pct = 0.5, min_depth_usd = 50000;
  bool book = true;
  int gainers_top = 25;
  double gainers_min_change = 0.02;
  std::string flatten_time = "23:55";
  double weekend_size = 0.5;
  int keep_runs = 60;
  std::string site_url = "https://ocacore.com/crypto/cip";
};

// the keys etc/oca_cip.json may set (oca_public model_settings.CIP_KEYS, in that order; not site_url)
inline std::vector<model_settings::Field> settings_fields(Settings &s) {
  return {{"source", 's', &s.source}, {"quotes", 'l', &s.quotes}, {"min_quote_volume", 'f', &s.min_quote_volume},
          {"min_price", 'f', &s.min_price}, {"include_stablecoins", 'b', &s.include_stablecoins}, {"candidates", 'i', &s.candidates},
          {"always", 'l', &s.always}, {"hourly_days", 'i', &s.hourly_days}, {"min_bars", 'i', &s.min_bars},
          {"fresh_bars", 'i', &s.fresh_bars}, {"breakout_hours", 'i', &s.breakout_hours}, {"min_score", 'f', &s.min_score},
          {"daytrade_top", 'i', &s.daytrade_top}, {"daytrade_min_score", 'f', &s.daytrade_min_score},
          {"daytrade_lookback", 'i', &s.daytrade_lookback}, {"peak_threshold", 'f', &s.peak_threshold},
          {"peak_soon_hours", 'i', &s.peak_soon_hours}, {"max_spread_pct", 'f', &s.max_spread_pct},
          {"min_depth_usd", 'f', &s.min_depth_usd}, {"book", 'b', &s.book}, {"gainers_top", 'i', &s.gainers_top},
          {"gainers_min_change", 'f', &s.gainers_min_change}, {"flatten_time", 's', &s.flatten_time},
          {"weekend_size", 'f', &s.weekend_size}, {"keep_runs", 'i', &s.keep_runs}};
}

// _f(value): a finite float, or nothing
inline opt F(const Value *v) {
  if(!v) return std::nullopt;
  double x;
  if(v->kind == Value::FLOAT) x = v->f;
  else if(v->kind == Value::INT) x = (double)v->i;
  else if(v->kind == Value::BOOL) x = v->b ? 1.0 : 0.0;
  else if(v->kind == Value::STR) { x = py::num(v->s); }
  else return std::nullopt;
  if(std::isnan(x) || std::isinf(x)) return std::nullopt;
  return x;
}
inline opt F(double x) { if(std::isnan(x) || std::isinf(x)) return std::nullopt; return x; }
inline Value num(double x) { return Value::number(x); }
inline Value num_or_none(const opt &o) { return o ? Value::number(*o) : Value::null(); }
inline Value integer(long long x) { return Value::integer(x); }
inline Value str(const std::string &s) { return Value::str(s); }
inline Value boolean(bool b) { return Value::boolean(b); }
inline double or0(const opt &o) { return o ? *o : 0.0; }

// px(value): a price rounded to 6 significant figures (a float, or NaN)
inline double px(const opt &v) { return v ? std::strtod(py::g(*v, 6).c_str(), nullptr) : NaN; }
inline double px(double v) { return px(F(v)); }

// pstr(value): 67,123.45 / 583.865 / 0.0000125229 (never scientific)
inline std::string pstr(const opt &v) {
  if(!v) return "-";
  double x = *v;
  if(std::fabs(x) >= 1000) return py::comma(x, 2);
  if(std::fabs(x) >= 1e-4) return py::g(x, 6);
  std::string s = py::f(x, 12);
  while(!s.empty() && s.back() == '0') s.pop_back();
  return s;
}
inline std::string pstr(double v) { return pstr(F(v)); }
inline std::string pstr(const Value *v) { return pstr(F(v)); }

// bars_since_change: bars since the sign of the series last changed (0 = on the last bar); -1 = None
inline long long bars_since_change(const Series &x) {
  std::vector<int> s;
  for(double v : x) if(!pd::isna(v)) { int g = (v > 0) - (v < 0); if(g != 0) s.push_back(g); }
  if(s.size() < 2) return -1;
  long long last = -1;
  for(size_t i = 0; i + 1 < s.size(); i++) if(s[i + 1] != s[i]) last = (long long)i;
  return last < 0 ? -1 : (long long)s.size() - 2 - last;
}
inline Value bars_value(long long b) { return b < 0 ? Value::null() : Value::integer(b); }
inline Series sar_series(const Frame &h) { Series s; for(int v : h.sar_trend) s.push_back((double)v); return s; }

inline double change(const Series &close, size_t bars) {
  if(close.size() <= bars) return NaN;
  double base = close[close.size() - 1 - bars];
  return base ? close.back() / base - 1 : NaN;
}

// The bigger picture from the US Eastern days
inline std::string daily_trend(const Daily &d) {
  if(d.size() < 20) return "Mixed";
  Series e9 = pd::ewm_mean(d.close, pd::alpha_from_span(9)), e20 = pd::ewm_mean(d.close, pd::alpha_from_span(20));
  double ema9 = e9.back(), ema20 = e20.back(), last = d.close.back();
  if(last > ema20 && ema9 > ema20) return "Bullish";
  if(last < ema20 && ema9 < ema20) return "Bearish";
  return "Mixed";
}

inline int sgn(double x) { return (x > 0) - (x < 0); }

// measure: every measure of one coin (the dict's keys in Python's order)
inline Row measure(const Frame &h, const Daily &daily, const Row &snap, const Settings &st, bool forming) {
  size_t n = h.size();
  size_t L = n - 1, P = n - 2;
  double close = h.close[L];
  Series qv(n);
  for(size_t i = 0; i < n; i++) qv[i] = h.close[i] * h.volume[i];
  if(forming && qv.size() > 1) qv.pop_back();
  size_t m = qv.size();
  double vol_24h = pd::np_sum(qv, m > 24 ? m - 24 : 0, m);
  size_t prior_n = m > 24 ? m - 24 : 0;
  double days = (double)prior_n / 24;
  double avg_day = days >= 3 ? pd::np_sum(qv, 0, prior_n) / days : NaN;
  size_t w0 = n > 24 ? n - 24 : 0;                                          // window = h.iloc[-24:]
  long long hs = (long long)n - 1 - st.breakout_hours;                       // hist = h.iloc[-1-bh:-1]
  size_t h0 = hs < 0 ? 0 : (size_t)hs, h1 = n - 1;
  double high7 = pd::max(h.high, h0, h1), low7 = pd::min(h.low, h0, h1);
  opt atr = F(h.atr14[L]);
  // ADR from full days (Bars >= 20): mean of the last 10 (high - low) / open
  Series adr_v;
  for(size_t i = 0; i < daily.size(); i++)
    if(daily.bars[i] >= 20) adr_v.push_back((daily.high[i] - daily.low[i]) / daily.open[i]);
  double adr = adr_v.empty() ? NaN : pd::mean(adr_v, adr_v.size() > 10 ? adr_v.size() - 10 : 0, adr_v.size());

  double change_24h = change(h.close, 24);
  long long v_sar = h.sar_trend[L];
  long long v_macd = F(h.macd_signal[L]) ? sgn(h.macd[L] - h.macd_signal[L]) : 0;
  long long v_ema = F(h.ema20[L]) ? sgn(h.ema9[L] - h.ema20[L]) : 0;
  long long v_vwap = F(h.vwap[L]) ? sgn(close - h.vwap[L]) : 0;
  long long v_rsi = F(h.rsi14[L]) ? sgn(h.rsi14[L] - 50) : 0;
  long long v_di = F(h.minus_di[L]) ? sgn(h.plus_di[L] - h.minus_di[L]) : 0;
  long long v_day = change_24h == change_24h ? sgn(change_24h) : 0;
  long long dir_score = v_sar + v_macd + v_ema + v_vwap + v_rsi + v_di + v_day;
  std::string direction = dir_score >= 2 ? "Bullish" : dir_score <= -2 ? "Bearish" : "Mixed";
  double whi = pd::max(h.high, w0, n), wlo = pd::min(h.low, w0, n);
  double span = whi - wlo;

  Row r;
  clock::Local t = clock::to_et(h.time[L]);
  char asof[32];
  snprintf(asof, sizeof(asof), "%04d-%02u-%02u %02d:%02d", t.year, t.month, t.day, t.hour, t.minute);
  r["As_Of"] = str(asof);
  r["Close"] = num(close); r["Prev_Close"] = num(h.close[P]);
  r["Change_1h"] = num(change(h.close, 1)); r["Change_4h"] = num(change(h.close, 4)); r["Change_24h"] = num(change_24h);
  r["Change_7d"] = num(change(h.close, 168));
  r["High_24h"] = num(whi); r["Low_24h"] = num(wlo);
  r["Quote_Volume_24h"] = num(vol_24h); r["Avg_Day_Quote_Volume"] = num(avg_day);
  r["RVOL"] = num(avg_day && avg_day == avg_day ? vol_24h / avg_day : NaN);
  r["ATR_14"] = num_or_none(atr);
  r["ATR_Pct"] = num(atr && *atr && close ? *atr / close : NaN);
  r["ADR_Pct"] = num(adr == adr ? adr : NaN);
  r["RSI_14"] = num_or_none(F(h.rsi14[L])); r["ADX_14"] = num_or_none(F(h.adx14[L]));
  r["Plus_DI"] = num_or_none(F(h.plus_di[L])); r["Minus_DI"] = num_or_none(F(h.minus_di[L]));
  r["PSAR"] = num_or_none(F(h.psar[L])); r["SAR_Trend"] = integer(h.sar_trend[L]);
  r["SAR_Flip_Bars"] = bars_value(bars_since_change(sar_series(h)));
  r["MACD"] = num_or_none(F(h.macd[L])); r["MACD_Signal"] = num_or_none(F(h.macd_signal[L]));
  r["MACD_Hist"] = num_or_none(F(h.macd_hist[L])); r["MACD_Hist_Prev"] = num_or_none(F(h.macd_hist[P]));
  r["MACD_Cross_Bars"] = bars_value(bars_since_change(h.macd_hist));
  r["EMA_9"] = num_or_none(F(h.ema9[L])); r["EMA_20"] = num_or_none(F(h.ema20[L])); r["VWAP_Day"] = num_or_none(F(h.vwap[L]));
  r["High_7d"] = num(high7); r["Low_7d"] = num(low7);
  r["Breakout"] = str(close > high7 ? "Up" : close < low7 ? "Down" : "");
  r["High_30d"] = num(pd::max(h.high)); r["Low_30d"] = num(pd::min(h.low));
  r["Close_Location"] = num(span > 0 ? (close - wlo) / span : NaN);
  r["Daily_Trend"] = str(daily_trend(daily));
  const Value *nm = snap.get("name"), *sy = snap.get("symbol"), *nw = snap.get("new"), *vc = snap.get("volume_change_24h_pct");
  auto truthy = [](const Value *v) {
    if(!v) return false;
    switch(v->kind) {
      case Value::NUL: return false;
      case Value::BOOL: return v->b;
      case Value::INT: return v->i != 0;
      case Value::FLOAT: return v->f != 0;      // NaN is true in Python
      case Value::STR: return !v->s.empty();
    }
    return false;
  };
  r["Name"] = truthy(nm) ? *nm : str("");
  r["Symbol"] = truthy(sy) ? *sy : str("");
  bool nw_eq = !(nw && nw->is_nan());          // snap.get('new') == snap.get('new')
  r["New_Listing"] = boolean(nw_eq ? truthy(nw) : false);
  opt vcf = F(vc);
  r["Volume_Change_24h"] = vcf ? num((*vcf ? *vcf : 0.0) / 100) : num(NaN);
  r["Vote_SAR"] = integer(v_sar); r["Vote_MACD"] = integer(v_macd); r["Vote_EMA"] = integer(v_ema);
  r["Vote_VWAP"] = integer(v_vwap); r["Vote_RSI"] = integer(v_rsi); r["Vote_DI"] = integer(v_di); r["Vote_Day"] = integer(v_day);
  r["Direction_Score"] = integer(dir_score); r["Direction"] = str(direction);
  double h30 = r.f("High_30d");
  r["Dist_30d_High"] = num(h30 ? close / h30 - 1 : NaN);
  return r;
}

// _steps: the points of the first threshold reached (thresholds high to low); the points keep their Python type
struct Step { double threshold; Value points; };
inline Value steps(const opt &v, const std::vector<Step> &st) {
  if(!v) return num(0.0);
  for(auto &s : st) if(*v >= s.threshold) return s.points;
  return num(0.0);
}
inline Value steps(double v, const std::vector<Step> &st) { return v != v ? num(0.0) : steps(opt(v), st); }

inline double peak_points(const PeakStatus &s, int soon) {
  if(s.state == "in") return 10.0;
  if(s.state == "next") return s.hours_until <= soon ? 7.0 : s.hours_until <= 6 ? 4.0 : 0.0;
  return 0.0;
}

// score: the CIP score parts and total (m holds measure() + Peak_Status in `status`)
inline Row score(const Row &m, const PeakStatus &status, const Settings &st) {
  std::string dir = m.s("Direction");
  long long ds = m.get("Direction_Score")->i;
  int side = dir == "Bullish" ? 1 : dir == "Bearish" ? -1 : (ds > 0 ? 1 : ds < 0 ? -1 : (or0(F(m.get("Change_24h"))) >= 0 ? 1 : -1));
  int fresh = st.fresh_bars;
  double move = std::max(std::fabs(or0(F(m.get("Change_24h")))), 2 * std::fabs(or0(F(m.get("Change_4h")))));
  bool sar_al = m.get("SAR_Trend")->i == side;
  const Value *sfb = m.get("SAR_Flip_Bars");
  long long sar = sar_al && sfb->kind == Value::INT && sfb->i < fresh ? 10 : sar_al ? 4 : 0;
  opt hist = F(m.get("MACD_Hist")), hist_prev = F(m.get("MACD_Hist_Prev"));
  bool macd_al = hist && sgn(*hist) == side;
  const Value *mcb = m.get("MACD_Cross_Bars");
  long long macd;
  if(macd_al && mcb->kind == Value::INT && mcb->i < fresh) macd = 10;
  else if(macd_al && hist_prev && (*hist - *hist_prev) * side > 0) macd = 6;
  else macd = macd_al ? 3 : 0;
  double adx = or0(F(m.get("ADX_14")));
  bool di_al = m.get("Vote_DI")->i == side;
  long long trend = adx >= 25 && di_al ? 8 : adx >= 20 && di_al ? 5 : adx >= 20 ? 2 : 0;
  std::string bo = m.s("Breakout");
  double c = m.f("Close");
  long long breakout;
  if((side > 0 && bo == "Up") || (side < 0 && bo == "Down")) breakout = 8;
  else if((side > 0 && c >= 0.98 * m.f("High_7d")) || (side < 0 && c <= 1.02 * m.f("Low_7d"))) breakout = 3;
  else breakout = 0;
  auto I = [](long long x) { return Value::integer(x); };
  Row parts;
  parts["Score_Volume"] = steps(m.f("RVOL"), {{4, I(25)}, {3, I(21)}, {2, I(16)}, {1.5, I(10)}, {1.2, I(5)}});
  parts["Score_Move"] = steps(move, {{0.10, I(15)}, {0.06, I(12)}, {0.03, I(8)}, {0.015, I(4)}});
  parts["Score_Range"] = steps(m.f("ATR_Pct"), {{0.03, I(10)}, {0.02, I(7)}, {0.012, I(4)}, {0.008, I(2)}});
  parts["Score_Peak"] = num(peak_points(status, st.peak_soon_hours));
  parts["Score_SAR"] = I(sar); parts["Score_MACD"] = I(macd); parts["Score_Trend"] = I(trend); parts["Score_Breakout"] = I(breakout);
  parts["Score_Liquidity"] = steps(m.f("Quote_Volume_24h"), {{50e6, I(4)}, {10e6, I(2)}});
  std::vector<Value> act = {*parts.get("Score_Volume"), *parts.get("Score_Move"), *parts.get("Score_Range"), *parts.get("Score_Peak")};
  std::vector<Value> all;
  for(auto &kv : parts.kv) all.push_back(kv.second);
  Value activity = py::sum(act), total = py::sum(all);
  // total - activity: an int when both are ints, else a float
  Value setup;
  if(total.kind == Value::INT && activity.kind == Value::INT) setup = Value::integer(total.i - activity.i);
  else setup = Value::number(total.as_float() - activity.as_float());
  Row s;
  s["CIP_Score"] = num(py::round(total.as_float(), 1));
  s["Activity_Score"] = num(activity.as_float());
  s["Setup_Score"] = num(setup.as_float());
  s["Side"] = str(side > 0 ? "Long" : "Short");
  for(auto &kv : parts.kv) s[kv.first] = kv.second;
  return s;
}

// plan: the action and the swing levels
inline Row plan(const Row &m, const Row &s, const Settings &st) {
  static const std::map<std::string, std::string> act = {{"Bullish", "LONG WATCH"}, {"Bearish", "SHORT WATCH"}};
  std::string dir = m.s("Direction");
  std::string action = s.f("CIP_Score") >= st.min_score ? (act.count(dir) ? act.at(dir) : "WATCH") : "WATCH";
  double atr = or0(F(m.get("ATR_14")));
  Row out;
  out["Action"] = str(action); out["Entry"] = num(NaN); out["Stop"] = num(NaN); out["Target_1"] = num(NaN);
  out["Target_2"] = num(NaN); out["Risk_Per_Unit"] = num(NaN);
  if(atr <= 0) return out;
  bool lng = s.s("Side") == "Long";
  double entry = lng ? m.f("High_24h") : m.f("Low_24h");
  double stop = lng ? entry - 1.5 * atr : entry + 1.5 * atr;
  opt sar = F(m.get("PSAR"));
  if(sar && (lng ? (stop < *sar && *sar < entry) : (entry < *sar && *sar < stop))) stop = *sar;
  double risk = std::fabs(entry - stop);
  int sign = lng ? 1 : -1;
  out["Entry"] = num(px(entry)); out["Stop"] = num(px(stop)); out["Target_1"] = num(px(entry + sign * risk));
  out["Target_2"] = num(px(entry + sign * 2 * risk)); out["Risk_Per_Unit"] = num(px(risk));
  return out;
}

// reasons: plain words for the strongest signals
inline std::string reasons(const Row &m, const Row &s, const PeakStatus &status) {
  std::vector<std::string> out;
  double rvol = m.f("RVOL"), c24 = m.f("Change_24h"), c4 = m.f("Change_4h");
  if(rvol == rvol && rvol >= 1.5) out.push_back("24h volume " + py::f(rvol, 1) + "x an average day");
  if(c24 == c24 && std::fabs(c24) >= 0.03) out.push_back("moved " + py::pct(c24, 1, true) + " in 24h");
  if(c4 == c4 && std::fabs(c4) >= 0.02) out.push_back(py::pct(c4, 1, true) + " in 4h");
  if(s.f("Score_Peak") >= 7)
    out.push_back(status.state == "in" ? std::string("in its peak hours") : "peak hours start " + status.window.start + " ET");
  if(s.f("Score_SAR") == 10) {
    const Value *b = m.get("SAR_Flip_Bars");
    long long bars = b->kind == Value::INT ? b->i : 0;
    std::string when = !bars ? "this hour" : bars == 1 ? "1 hour ago" : std::to_string(bars) + " hours ago";
    out.push_back(std::string("SAR flipped ") + (m.get("SAR_Trend")->i > 0 ? "up" : "down") + " " + when);
  }
  if(s.f("Score_MACD") == 10) out.push_back("fresh MACD cross");
  if(s.f("Score_Breakout") == 8) out.push_back(std::string("broke the 7 day ") + (m.s("Breakout") == "Up" ? "high" : "low"));
  if(s.f("Score_Trend") == 8) out.push_back("strong trend (ADX " + py::f(m.f("ADX_14"), 0) + ")");
  const Value *nl = m.get("New_Listing");
  if(nl && nl->kind == Value::BOOL && nl->b) out.push_back("new Coinbase listing");
  opt rsi = F(m.get("RSI_14"));
  if(rsi && ((s.s("Side") == "Long" && *rsi >= 80) || (s.s("Side") == "Short" && *rsi <= 20)))
    out.push_back("extended (RSI " + py::f(*rsi, 0) + "), chasing risk");
  std::string j;
  for(size_t i = 0; i < out.size(); i++) j += (i ? "; " : "") + out[i];
  return j;
}

}  // namespace cip
}  // namespace oca

#endif  // __OCA_CIP_SIGNALS_H__
