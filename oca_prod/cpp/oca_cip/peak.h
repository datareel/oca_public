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
// peak.h: peak-hour tracking (oca_public python/oca_market/peak_hours.py's twin): each coin's hour-of-week
// profile (168 buckets, US Eastern) from its hourly candles, the market profile (the mean of the coins'),
// the peak windows (runs of hours with activity at or above the threshold) and where now sits against them.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CIP_PEAK_H__
#define __OCA_CIP_PEAK_H__

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "indicators.h"
#include "oca_clock.h"
#include "pd.h"

namespace oca {
namespace cip {

const double VOLUME_WEIGHT = 0.6;
const double DEFAULT_THRESHOLD = 1.2;

// One profile (PROFILE_COLUMNS): 168 rows, how = 0 .. 167
struct Profile {
  std::vector<long long> n = std::vector<long long>(168, 0);
  Series quote_volume = Series(168, NaN), range_pct = Series(168, NaN), ret_pct = Series(168, NaN),
         up_frac = Series(168, NaN), vol_index = Series(168, NaN), range_index = Series(168, NaN),
         activity = Series(168, NaN);
  long long total() const { long long s = 0; for(auto x : n) s += x; return s; }
};

// pandas groupby mean: the Kahan sum of a group / its count (NaN skipped)
inline double group_mean(const Series &v) {
  double s = 0, c = 0;
  long long k = 0;
  for(double x : v) {
    if(pd::isna(x)) continue;
    double y = x - c, t = s + y;
    c = t - s - y;
    s = t;
    k++;
  }
  return k ? s / (double)k : NaN;
}

// Centered rolling mean (width 3, min_periods 1) that wraps Sunday 23:00 into Monday 00:00
inline Series circular_smooth(const Series &x, int width = 3) {
  if(width <= 1) return x;
  int half = width / 2;
  Series w;
  for(int i = 168 - half; i < 168; i++) w.push_back(x[i]);
  for(double v : x) w.push_back(v);
  for(int i = 0; i < half; i++) w.push_back(x[i]);
  // pandas FixedWindowIndexer(center=True): end = i + 1 + offset (clipped), start = end - width (clipped)
  int64_t n = (int64_t)w.size(), off = (width - 1) / 2;
  std::vector<int64_t> st(n), en(n);
  for(int64_t i = 0; i < n; i++) {
    en[i] = std::min<int64_t>(n, i + 1 + off);
    st[i] = std::max<int64_t>(0, en[i] - width);
  }
  Series sm = pd::rolling_mean_bounds(w, st, en, 1);
  return Series(sm.begin() + half, sm.begin() + half + 168);
}

// build_profile: hourly bars (time, open, high, low, close, volume) -> the coin's profile
inline Profile build_profile(const Frame &h) {
  Profile p;
  std::vector<std::vector<double>> qv(168), rg(168), rt(168), up(168);
  Series all_qv, all_rg;
  for(size_t i = 0; i < h.size(); i++) {
    double o = h.open[i], hi = h.high[i], lo = h.low[i], c = h.close[i];
    if(pd::isna(o) || pd::isna(hi) || pd::isna(lo) || pd::isna(c) || !(o > 0)) continue;
    int how = clock::hour_of_week(h.time[i]);
    double q = c * h.volume[i], r = (hi - lo) / o * 100, ret = (c / o - 1) * 100;
    p.n[how]++;
    qv[how].push_back(q); rg[how].push_back(r); rt[how].push_back(ret); up[how].push_back(c > o ? 1.0 : 0.0);
    all_qv.push_back(q); all_rg.push_back(r);
  }
  if(all_qv.empty()) return p;
  for(int k = 0; k < 168; k++)
    if(p.n[k]) {
      p.quote_volume[k] = group_mean(qv[k]); p.range_pct[k] = group_mean(rg[k]);
      p.ret_pct[k] = group_mean(rt[k]); p.up_frac[k] = group_mean(up[k]);
    }
  double vol_mean = pd::mean(all_qv), range_mean = pd::mean(all_rg);
  Series raw(168);
  for(int k = 0; k < 168; k++) {
    p.vol_index[k] = vol_mean > 0 ? p.quote_volume[k] / vol_mean : NaN;
    p.range_index[k] = range_mean > 0 ? p.range_pct[k] / range_mean : NaN;
    raw[k] = VOLUME_WEIGHT * p.vol_index[k] + (1 - VOLUME_WEIGHT) * p.range_index[k];
  }
  p.activity = circular_smooth(raw, 3);
  return p;
}

// market_profile: the mean of the coins' profiles (each coin equally); quote_volume stays NaN
inline Profile market_profile(const std::vector<Profile> &profiles) {
  Profile out;
  std::vector<const Profile *> ps;
  for(auto &p : profiles) if(p.total() > 0) ps.push_back(&p);
  if(ps.empty()) return out;
  for(int k = 0; k < 168; k++) {
    Series rg, rt, uf, vi, ri, ac;
    long long n = 0;
    for(auto *p : ps) {
      n += p->n[k];
      rg.push_back(p->range_pct[k]); rt.push_back(p->ret_pct[k]); uf.push_back(p->up_frac[k]);
      vi.push_back(p->vol_index[k]); ri.push_back(p->range_index[k]); ac.push_back(p->activity[k]);
    }
    out.n[k] = n;
    // DataFrame.update keeps the old value (NaN) where the group mean is NaN: the same here
    out.range_pct[k] = group_mean(rg); out.ret_pct[k] = group_mean(rt); out.up_frac[k] = group_mean(uf);
    out.vol_index[k] = group_mean(vi); out.range_index[k] = group_mean(ri); out.activity[k] = group_mean(ac);
  }
  return out;
}

struct Window {
  int start_how = 0, end_how = 0, hours = 0;
  std::string start, end;
  double activity = NaN, ret_pct = NaN, up_frac = NaN;
};

inline Window make_window(const Profile &p, int start_how, int hours) {
  Window w;
  Series a, r, u;
  for(int k = 0; k < hours; k++) {
    int how = (start_how + k) % 168;
    a.push_back(p.activity[how]); r.push_back(p.ret_pct[how]); u.push_back(p.up_frac[how]);
  }
  w.start_how = start_how; w.end_how = (start_how + hours) % 168; w.hours = hours;
  w.start = clock::how_label(start_how); w.end = clock::how_label(w.end_how);
  w.activity = pd::mean(a); w.ret_pct = pd::mean(r); w.up_frac = pd::mean(u);
  return w;
}

// peak_windows: busiest first (a stable sort, as pandas sort_values on one column is... quicksort: see below)
inline std::vector<Window> peak_windows(const Profile &p, double threshold = DEFAULT_THRESHOLD, int min_hours = 1) {
  std::vector<bool> hot(168);
  bool all = true, any = false;
  for(int k = 0; k < 168; k++) { hot[k] = p.activity[k] >= threshold; all = all && hot[k]; any = any || hot[k]; }
  if(all) return {make_window(p, 0, 168)};
  if(!any) return {};
  int first_cold = 0;
  while(hot[first_cold]) first_cold++;      // idxmin of a bool series: the first False
  std::vector<std::pair<int, int>> runs;
  int start = -1;
  for(int i = 1; i < 169; i++) {
    int how = (first_cold + i) % 168;
    if(hot[how] && start < 0) start = first_cold + i;
    else if(!hot[how] && start >= 0) { runs.push_back({start, first_cold + i}); start = -1; }
  }
  std::vector<Window> rows;
  for(auto &r : runs) if(r.second - r.first >= min_hours) rows.push_back(make_window(p, r.first % 168, r.second - r.first));
  // sort_values('activity', ascending=False): pandas sorts one column with numpy quicksort (not stable); with
  // distinct activities the order is the same as a stable sort, NaN last
  std::stable_sort(rows.begin(), rows.end(), [](const Window &a, const Window &b) {
    if(pd::isna(a.activity)) return false;
    if(pd::isna(b.activity)) return true;
    return a.activity > b.activity;
  });
  return rows;
}

struct PeakStatus {
  std::string state = "none";      // in, next, none
  Window window;
  int hours_left = 0, hours_until = 999;
};

inline PeakStatus window_status(const std::vector<Window> &windows, int64_t now) {
  PeakStatus s;
  if(windows.empty()) return s;
  int cur = clock::hour_of_week(now);
  int best = -1;
  for(auto &w : windows) {
    int offset = ((cur - w.start_how) % 168 + 168) % 168;
    if(offset < w.hours) { s.state = "in"; s.window = w; s.hours_left = w.hours - offset; return s; }
    int until = ((w.start_how - cur) % 168 + 168) % 168;
    if(best < 0 || until < best) { best = until; s.window = w; }
  }
  s.state = "next"; s.hours_until = best;
  return s;
}

}  // namespace cip
}  // namespace oca

#endif  // __OCA_CIP_PEAK_H__
