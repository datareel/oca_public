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
// pd.h: the pandas and numpy arithmetic the CIP port needs, done the way pandas does it, so every number is the
// same double as oca_public's Python (the port's parity rule):
//
//   ewm_mean      Series.ewm(span= / alpha=, adjust=False).mean()  (pandas' ewm recursion and weights, NaN gaps)
//   rolling_mean  Series.rolling(w, min_periods).mean()            (Kahan add / remove, the same-value rule)
//   rolling_sum   Series.rolling(w, min_periods).sum()
//   cumsum_by     Series.groupby(keys).cumsum()                    (Kahan per group)
//   np_sum        Series.sum() / numpy sum                         (numpy pairwise summation, NaN skipped)
//   mean          Series.mean()                                    (the pairwise sum / the count)
//   group_sum     DataFrame.groupby(...).agg(sum)                  (Kahan per group)
//
// A series is a std::vector<double>; NaN is "missing" as in pandas. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PD_H__
#define __OCA_PD_H__

#include <cmath>
#include <algorithm>
#include <cstdint>
#include <limits>
#include <map>
#include <vector>

namespace oca {
namespace pd {

using Series = std::vector<double>;
const double NaN = std::numeric_limits<double>::quiet_NaN();
inline bool isna(double v) { return v != v; }

// pandas get_center_of_mass, then alpha = 1 / (1 + com)
inline double alpha_from_span(double span) { double com = (span - 1) / 2.0; return 1.0 / (1.0 + com); }
inline double alpha_from_alpha(double a) { double com = (1 - a) / a; return 1.0 / (1.0 + com); }

// ewm(...).mean(), adjust=False, ignore_na=False, min_periods=0 (pandas' ewm aggregation)
inline Series ewm_mean(const Series &x, double alpha) {
  size_t n = x.size();
  Series out(n, NaN);
  if(!n) return out;
  double old_wt_factor = 1.0 - alpha, new_wt = alpha;   // adjust=False
  double weighted = x[0];
  int64_t nobs = !isna(weighted);
  out[0] = nobs >= 1 ? weighted : NaN;
  double old_wt = 1.0;
  for(size_t i = 1; i < n; i++) {
    double cur = x[i];
    bool obs = !isna(cur);
    nobs += obs;
    if(!isna(weighted)) {
      old_wt *= old_wt_factor;          // a missing value decays the old weight too (ignore_na=False)
      if(obs) {
        if(weighted != cur) {
          weighted = old_wt * weighted + new_wt * cur;
          weighted /= (old_wt + new_wt);
        }
        old_wt = 1.0;                   // adjust=False
      }
    } else if(obs) {
      weighted = cur;
    }
    out[i] = nobs >= 1 ? weighted : NaN;
  }
  return out;
}

// ---- rolling (pandas roll_mean / roll_sum on a fixed window) ----
struct RollState {
  int64_t nobs = 0, neg_ct = 0, same = 0;
  double sum = 0, comp_add = 0, comp_remove = 0, prev = 0;
  void add(double v) {
    if(isna(v)) return;
    nobs++;
    double y = v - comp_add, t = sum + y;
    comp_add = t - sum - y;
    sum = t;
    if(std::signbit(v)) neg_ct++;
    if(v == prev) same++;
    else same = 1;
    prev = v;
  }
  void remove(double v) {
    if(isna(v)) return;
    nobs--;
    double y = -v - comp_remove, t = sum + y;
    comp_remove = t - sum - y;
    sum = t;
    if(std::signbit(v)) neg_ct--;
  }
};

// pandas' variable-bounds rolling loop (start / end per output row, both increasing)
template <class Calc>
inline Series rolling_bounds(const Series &x, const std::vector<int64_t> &start, const std::vector<int64_t> &end, int64_t minp,
                             Calc calc) {
  int64_t n = (int64_t)start.size();
  Series out(n, NaN);
  RollState st;
  for(int64_t i = 0; i < n; i++) {
    int64_t s = start[i], e = end[i];
    if(i == 0 || s >= end[i - 1]) {
      st = RollState();
      st.prev = s < (int64_t)x.size() ? x[s] : NaN;
      st.same = 0;
      for(int64_t j = s; j < e; j++) st.add(x[j]);
    } else {
      for(int64_t j = start[i - 1]; j < s; j++) st.remove(x[j]);
      for(int64_t j = end[i - 1]; j < e; j++) st.add(x[j]);
    }
    out[i] = calc(st, minp);
  }
  return out;
}

// A trailing fixed window (FixedWindowIndexer): end = i + 1, start = end - w (clipped)
template <class Calc> inline Series rolling(const Series &x, int64_t w, int64_t minp, Calc calc) {
  int64_t n = (int64_t)x.size();
  std::vector<int64_t> st(n), en(n);
  for(int64_t i = 0; i < n; i++) { en[i] = i + 1; st[i] = std::max<int64_t>(0, en[i] - w); }
  return rolling_bounds(x, st, en, minp, calc);
}

inline double calc_mean(const RollState &s, int64_t mp) {
  if(s.nobs >= mp && s.nobs > 0) {
    double r = s.sum / (double)s.nobs;
    if(s.same >= s.nobs) r = s.prev;
    else if(s.neg_ct == 0 && r < 0) r = 0;
    else if(s.neg_ct == s.nobs && r > 0) r = 0;
    return r;
  }
  return NaN;
}

inline Series rolling_mean_bounds(const Series &x, const std::vector<int64_t> &st, const std::vector<int64_t> &en,
                                  int64_t minp) {
  return rolling_bounds(x, st, en, minp, calc_mean);
}

inline Series rolling_mean(const Series &x, int64_t w, int64_t minp = -1) {
  return rolling(x, w, minp < 0 ? w : minp, calc_mean);
}

inline Series rolling_sum(const Series &x, int64_t w, int64_t minp = -1) {
  return rolling(x, w, minp < 0 ? w : minp, [](const RollState &s, int64_t mp) {
    if(s.nobs == 0 && mp == 0) return 0.0;
    if(s.nobs >= mp) return s.same >= s.nobs ? s.prev * (double)s.nobs : s.sum;
    return NaN;
  });
}

// groupby(keys).cumsum(): Kahan per group, NaN stays NaN and adds nothing
template <class K> inline Series cumsum_by(const Series &x, const std::vector<K> &keys) {
  std::map<K, std::pair<double, double>> acc;    // key -> (sum, compensation)
  Series out(x.size(), NaN);
  for(size_t i = 0; i < x.size(); i++) {
    double v = x[i];
    if(isna(v)) continue;
    auto &a = acc[keys[i]];
    double y = v - a.second, t = a.first + y;
    a.second = t - a.first - y;
    a.first = t;
    out[i] = t;
  }
  return out;
}

// numpy's pairwise summation (pairwise_sum in numpy/core/src/umath/loops_utils.h)
inline double pairwise(const double *a, size_t n) {
  if(n < 8) {
    double res = 0.;
    for(size_t i = 0; i < n; i++) res += a[i];
    return res;
  }
  if(n <= 128) {
    double r[8];
    for(int k = 0; k < 8; k++) r[k] = a[k];
    size_t i;
    for(i = 8; i < n - (n % 8); i += 8)
      for(int k = 0; k < 8; k++) r[k] += a[i + k];
    double res = ((r[0] + r[1]) + (r[2] + r[3])) + ((r[4] + r[5]) + (r[6] + r[7]));
    for(; i < n; i++) res += a[i];
    return res;
  }
  size_t n2 = n / 2;
  n2 -= n2 % 8;
  return pairwise(a, n2) + pairwise(a + n2, n - n2);
}

// Series.sum() (skipna: NaN as 0, as nanops fills them)
inline double np_sum(const Series &x, size_t from = 0, size_t to = SIZE_MAX) {
  if(to > x.size()) to = x.size();
  if(from >= to) return 0.0;
  Series v(x.begin() + from, x.begin() + to);
  for(auto &d : v) if(isna(d)) d = 0.0;
  return pairwise(v.data(), v.size());
}

// Series.mean() (skipna; NaN when nothing is there)
inline double mean(const Series &x, size_t from = 0, size_t to = SIZE_MAX) {
  if(to > x.size()) to = x.size();
  size_t cnt = 0;
  for(size_t i = from; i < to; i++) if(!isna(x[i])) cnt++;
  if(!cnt) return NaN;
  return np_sum(x, from, to) / (double)cnt;
}

inline double max(const Series &x, size_t from = 0, size_t to = SIZE_MAX) {
  if(to > x.size()) to = x.size();
  double m = NaN;
  for(size_t i = from; i < to; i++) if(!isna(x[i]) && (isna(m) || x[i] > m)) m = x[i];
  return m;
}
inline double min(const Series &x, size_t from = 0, size_t to = SIZE_MAX) {
  if(to > x.size()) to = x.size();
  double m = NaN;
  for(size_t i = from; i < to; i++) if(!isna(x[i]) && (isna(m) || x[i] < m)) m = x[i];
  return m;
}

// The Kahan sum pandas' groupby sum uses (group_sum), over one group's values
inline double kahan_sum(const Series &x) {
  double s = 0, c = 0;
  bool any = false;
  for(double v : x) {
    if(isna(v)) continue;
    any = true;
    double y = v - c, t = s + y;
    c = t - s - y;
    s = t;
  }
  (void)any;
  return s;
}

// Series.quantile(q), linear (np.quantile's virtual index and lerp); NaN skipped, NaN when nothing is left
inline double quantile(const Series &x, double q) {
  std::vector<double> v;
  for(double d : x) if(!isna(d)) v.push_back(d);
  if(v.empty()) return NaN;
  std::sort(v.begin(), v.end());
  double n = (double)v.size();
  double virt = (n - 1) * q;                 // numpy method "linear"
  if(virt >= n - 1) return v.back();
  if(virt < 0) return v.front();
  double prev = std::floor(virt);
  size_t pi = (size_t)prev, ni = pi + 1;
  double gamma = virt - prev;
  double a = v[pi], b = v[ni], d = b - a;
  double r = a + d * gamma;
  if(gamma >= 0.5) r = b - d * (1 - gamma);
  return r;
}

inline Series diff(const Series &x) {
  Series o(x.size(), NaN);
  for(size_t i = 1; i < x.size(); i++) o[i] = x[i] - x[i - 1];
  return o;
}
inline Series shift(const Series &x, int k = 1) {
  Series o(x.size(), NaN);
  for(size_t i = (size_t)k; i < x.size(); i++) o[i] = x[i - k];
  return o;
}

}  // namespace pd
}  // namespace oca

#endif  // __OCA_PD_H__
