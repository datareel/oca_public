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
// indicators.h: the CIP technical indicators (oca_public python/oca_cip/indicators.py's twin, number for number):
// SMA 50 / 200, EMA 9 / 20, VWAP (the US Eastern day's, or a rolling 20 bar one), MACD (12, 26, 9), RSI 14 and
// ADX / +DI / -DI / ATR 14 (Wilder smoothing), Parabolic SAR, the warm-up blanking, and the trend votes.
// Bars come in as an OHLCV frame indexed by US Eastern time (marketdata.to_ohlcv). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CIP_INDICATORS_H__
#define __OCA_CIP_INDICATORS_H__

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "pd.h"

namespace oca {
namespace cip {

using pd::NaN;
using pd::Series;

// An OHLCV frame (hourly bars, oldest first) and the indicator columns calculate_indicators adds
struct Frame {
  std::vector<int64_t> time;          // bar start, Unix seconds UTC (the index is its US Eastern time)
  Series open, high, low, close, volume;
  Series sma50, sma200, ema9, ema20, vwap, psar, macd, macd_signal, macd_hist, rsi14, adx14, plus_di, minus_di, atr14;
  std::vector<int> sar_trend;
  size_t size() const { return close.size(); }
  int64_t et_day(size_t i) const { return clock::oca_day(time[i]); }
};

// Parabolic SAR (Wilder): the SAR values and the trend (1 up, -1 down)
inline void calculate_psar(const Series &high, const Series &low, const Series &close, Series &psar, std::vector<int> &trend_list,
                           double init_af = 0.02, double af_step = 0.02, double max_af = 0.2) {
  size_t n = close.size();
  psar.assign(n, NaN);
  trend_list.assign(n, 0);
  if(!n) return;
  int trend = n > 1 && close[1] >= close[0] ? 1 : -1;
  double sar = trend == 1 ? low[0] : high[0];
  double ep = trend == 1 ? high[0] : low[0];
  double af = init_af;
  psar[0] = sar; trend_list[0] = trend;
  // Python's min() / max() of three: the first of equal values, NaN compared as Python does
  auto pmin = [](double a, double b, double c) { double m = a; if(b < m) m = b; if(c < m) m = c; return m; };
  auto pmax = [](double a, double b, double c) { double m = a; if(b > m) m = b; if(c > m) m = c; return m; };
  for(size_t i = 1; i < n; i++) {
    sar = sar + af * (ep - sar);
    if(trend == 1) {
      sar = pmin(sar, low[i - 1], i >= 2 ? low[i - 2] : low[i - 1]);
      if(low[i] < sar) { trend = -1; sar = ep; ep = low[i]; af = init_af; }
      else if(high[i] > ep) { ep = high[i]; af = std::min(af + af_step, max_af); }
    } else {
      sar = pmax(sar, high[i - 1], i >= 2 ? high[i - 2] : high[i - 1]);
      if(high[i] > sar) { trend = 1; sar = ep; ep = high[i]; af = init_af; }
      else if(low[i] < ep) { ep = low[i]; af = std::min(af + af_step, max_af); }
    }
    psar[i] = sar; trend_list[i] = trend;
  }
}

inline void calculate_indicators(Frame &f, bool intraday) {
  size_t n = f.size();
  const Series &high = f.high, &low = f.low, &close = f.close, &volume = f.volume;
  f.sma50 = pd::rolling_mean(close, 50);
  f.sma200 = pd::rolling_mean(close, 200);
  f.ema9 = pd::ewm_mean(close, pd::alpha_from_span(9));
  f.ema20 = pd::ewm_mean(close, pd::alpha_from_span(20));

  Series tp(n), vol(n), tpv(n);
  for(size_t i = 0; i < n; i++) {
    tp[i] = (high[i] + low[i] + close[i]) / 3;
    vol[i] = volume[i] == 0 ? NaN : volume[i];
    tpv[i] = tp[i] * vol[i];
  }
  f.vwap.assign(n, NaN);
  if(intraday) {
    std::vector<int64_t> day(n);
    for(size_t i = 0; i < n; i++) day[i] = f.et_day(i);
    Series a = pd::cumsum_by(tpv, day), b = pd::cumsum_by(vol, day);
    for(size_t i = 0; i < n; i++) f.vwap[i] = a[i] / b[i];
  } else {
    Series a = pd::rolling_sum(tpv, 20, 1), b = pd::rolling_sum(vol, 20, 1);
    for(size_t i = 0; i < n; i++) f.vwap[i] = i < 19 ? NaN : a[i] / b[i];
  }

  Series ema_fast = pd::ewm_mean(close, pd::alpha_from_span(12)), ema_slow = pd::ewm_mean(close, pd::alpha_from_span(26));
  f.macd.assign(n, NaN);
  for(size_t i = 0; i < n; i++) f.macd[i] = ema_fast[i] - ema_slow[i];
  f.macd_signal = pd::ewm_mean(f.macd, pd::alpha_from_span(9));
  f.macd_hist.assign(n, NaN);
  for(size_t i = 0; i < n; i++) f.macd_hist[i] = f.macd[i] - f.macd_signal[i];

  // RSI 14 (Wilder)
  const double a14 = pd::alpha_from_alpha(1.0 / 14);
  Series delta = pd::diff(close), gain(n), loss(n);
  for(size_t i = 0; i < n; i++) {
    double d = delta[i];
    gain[i] = pd::isna(d) ? NaN : (d < 0 ? 0.0 : d);           // clip(lower=0)
    loss[i] = pd::isna(d) ? NaN : -(d > 0 ? 0.0 : d);          // -(clip(upper=0))
  }
  Series avg_gain = pd::ewm_mean(gain, a14), avg_loss = pd::ewm_mean(loss, a14);
  f.rsi14.assign(n, NaN);
  for(size_t i = 0; i < n; i++) {
    double al = avg_loss[i] == 0 ? NaN : avg_loss[i];
    double rs = avg_gain[i] / al;
    f.rsi14[i] = avg_loss[i] != 0 ? 100 - 100 / (1 + rs) : 100.0;   // .where(avg_loss != 0, 100.0)
  }

  // ADX, +DI, -DI and ATR (Wilder, 14)
  Series up = pd::diff(high), down(n, NaN), pdm(n), mdm(n), tr(n);
  Series dl = pd::diff(low);
  for(size_t i = 0; i < n; i++) down[i] = -dl[i];
  for(size_t i = 0; i < n; i++) {
    pdm[i] = (up[i] > down[i] && up[i] > 0) ? up[i] : 0.0;
    mdm[i] = (down[i] > up[i] && down[i] > 0) ? down[i] : 0.0;
    double pc = i ? close[i - 1] : NaN;
    double a = high[i] - low[i], b = std::fabs(high[i] - pc), c = std::fabs(low[i] - pc);
    double m = NaN;                                             // max(axis=1), NaN skipped
    for(double v : {a, b, c}) if(!pd::isna(v) && (pd::isna(m) || v > m)) m = v;
    tr[i] = m;
  }
  Series atr = pd::ewm_mean(tr, a14);
  f.atr14 = atr;
  Series ps = pd::ewm_mean(pdm, a14), ms = pd::ewm_mean(mdm, a14);
  f.plus_di.assign(n, NaN); f.minus_di.assign(n, NaN);
  for(size_t i = 0; i < n; i++) {
    double as = atr[i] == 0 ? NaN : atr[i];
    f.plus_di[i] = 100 * ps[i] / as;
    f.minus_di[i] = 100 * ms[i] / as;
  }
  Series dx(n);
  for(size_t i = 0; i < n; i++) {
    double s = f.plus_di[i] + f.minus_di[i];
    if(s == 0) s = NaN;
    dx[i] = 100 * std::fabs(f.plus_di[i] - f.minus_di[i]) / s;
  }
  f.adx14 = pd::ewm_mean(dx, a14);

  calculate_psar(high, low, close, f.psar, f.sar_trend);

  // the warm-up bars
  for(size_t i = 0; i < n && i < 19; i++) f.ema20[i] = NaN;
  for(size_t i = 0; i < n && i < 33; i++) f.macd[i] = f.macd_signal[i] = f.macd_hist[i] = NaN;
  for(size_t i = 0; i < n && i < 13; i++) f.rsi14[i] = f.atr14[i] = NaN;
  for(size_t i = 0; i < n && i < 27; i++) f.adx14[i] = f.plus_di[i] = f.minus_di[i] = NaN;
}

// US Eastern day bars from hourly bars (marketdata.daily_bars): Open first, High max, Low min, Close last,
// Volume sum (pandas' Kahan group sum), Bars count
struct Daily {
  std::vector<int64_t> day;     // local days since 1970-01-01
  Series open, high, low, close, volume, bars;
  size_t size() const { return day.size(); }
};

inline Daily daily_bars(const Frame &h) {
  Daily d;
  std::map<int64_t, std::vector<size_t>> groups;
  for(size_t i = 0; i < h.size(); i++) groups[h.et_day(i)].push_back(i);
  for(auto &g : groups) {
    Series vols;
    double hi = NaN, lo = NaN;
    double first = NaN, last = NaN;
    for(size_t i : g.second) {
      if(pd::isna(first) && !pd::isna(h.open[i])) first = h.open[i];
      if(!pd::isna(h.close[i])) last = h.close[i];
      if(!pd::isna(h.high[i]) && (pd::isna(hi) || h.high[i] > hi)) hi = h.high[i];
      if(!pd::isna(h.low[i]) && (pd::isna(lo) || h.low[i] < lo)) lo = h.low[i];
      vols.push_back(h.volume[i]);
    }
    d.day.push_back(g.first);
    d.open.push_back(first); d.high.push_back(hi); d.low.push_back(lo); d.close.push_back(last);
    d.volume.push_back(pd::kahan_sum(vols)); d.bars.push_back((double)g.second.size());
  }
  return d;
}

}  // namespace cip
}  // namespace oca

#endif  // __OCA_CIP_INDICATORS_H__
