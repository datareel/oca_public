// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/19/2026
// Date Last Modified: 11/19/2026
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
// patterns.h: the crypto pattern study (oca_public python/oca_patterns setups.py, outcome.py, study.py and
// oca_db/feeds/patterns.py's twin; personal 11/05: trade repeating setups, never forecasts). On hourly bars, the day
// VWAP resetting at 00:00 ET (the OCA day), ATR the mean hourly range of the 14 bars before:
//
//   flush_reclaim     a low 1.5 ATR or more under VWAP, then within 6 bars (the same day) the first close back above it
//   vwap_hold_break   3+ bars closing above VWAP with lows within 0.5 ATR of it, then a close above their high
//   range_breakout    a close above the prior 7 day high on 2x the average volume
//   flush             one bar falling 3 ATR or more open to low
//
// Each detection's outcome 4 and 12 hours on (MAE, MFE, target or stop first), summarized per setup and BTC regime.
// It measures how a repeating setup played out; it does not predict. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PATTERNS_PATTERNS_H__
#define __OCA_PATTERNS_PATTERNS_H__

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "feeds.h"
#include "oca_clock.h"
#include "pd.h"
#include "py_fmt.h"
#include "py_json.h"
#include "pyobj.h"
#include "records.h"

namespace oca {
namespace patterns {

using py::Obj;
using pd::Series;

static const int ATR_BARS = 14;
static const double WIN = 0.002;
static const char *SETUPS[4] = {"flush_reclaim", "vwap_hold_break", "range_breakout", "flush"};
inline std::string words(const std::string &s) {
  static const std::map<std::string, std::string> w = {{"flush_reclaim", "a flush under VWAP, then the reclaim"},
                                                       {"vwap_hold_break", "a hold at VWAP, then the break"},
                                                       {"range_breakout", "a 7 day breakout on volume"},
                                                       {"flush", "a forced-selling bar"}};
  return w.at(s);
}

struct Frame {
  std::vector<int64_t> t;   // bar start, UTC seconds (sorted, unique)
  Series open, high, low, close, volume;
  size_t size() const { return t.size(); }
};

// to_ohlcv: CANDLE rows -> a sorted frame, a duplicated start keeps the last row
inline Frame to_frame(const std::vector<py::Row> &rows) {
  std::map<int64_t, const py::Row *> m;
  for(auto &r : rows) m[records::parse_utc(r.s("start"))] = &r;
  Frame f;
  for(auto &kv : m) {
    f.t.push_back(kv.first);
    f.open.push_back(kv.second->f("open")); f.high.push_back(kv.second->f("high")); f.low.push_back(kv.second->f("low"));
    f.close.push_back(kv.second->f("close")); f.volume.push_back(kv.second->f("volume"));
  }
  return f;
}

// rolling(w, min_periods).max() of a series with NaNs
inline Series rolling_max(const Series &x, size_t w, size_t minp) {
  Series out(x.size(), NAN);
  for(size_t i = 0; i < x.size(); i++) {
    size_t a = i + 1 >= w ? i + 1 - w : 0, n = 0;
    double m = -INFINITY;
    for(size_t k = a; k <= i; k++) if(x[k] == x[k]) { n++; if(x[k] > m) m = x[k]; }
    if(n >= minp) out[i] = m;
  }
  return out;
}

inline Series day_vwap(const Frame &f) {
  size_t n = f.size();
  Series tpv(n), vol(n);
  std::vector<int64_t> day(n);
  for(size_t i = 0; i < n; i++) {
    double tp = (f.high[i] + f.low[i] + f.close[i]) / 3;
    double v = f.volume[i] != f.volume[i] ? f.volume[i] : (f.volume[i] < 0 ? 0.0 : f.volume[i]);
    tpv[i] = tp * v; vol[i] = v;
    day[i] = clock::to_et(f.t[i]).days;
  }
  Series a = pd::cumsum_by(tpv, day), b = pd::cumsum_by(vol, day), out(n);
  for(size_t i = 0; i < n; i++) { double d = b[i] == 0 ? NAN : b[i]; out[i] = a[i] / d; }
  return out;
}

struct Detection { std::string setup; size_t i; std::string time; double entry, stop, target, atr, vwap; bool has_vwap; std::string note; };

inline std::vector<Detection> detect(const Frame &f) {
  std::vector<Detection> out;
  size_t n = f.size();
  if(n < (size_t)ATR_BARS + 10) return out;
  Series W = day_vwap(f);
  Series rng(n);
  for(size_t i = 0; i < n; i++) rng[i] = f.high[i] - f.low[i];
  Series A = pd::rolling_mean(pd::shift(rng, 1), ATR_BARS), VA = pd::rolling_mean(pd::shift(f.volume, 1), 24 * 7, 48);
  Series H7 = rolling_max(pd::shift(f.high, 1), 24 * 7, 48);
  const Series &o = f.open, &h = f.high, &l = f.low, &c = f.close, &v = f.volume;
  std::vector<int64_t> dday(n);
  for(size_t i = 0; i < n; i++) dday[i] = clock::to_et(f.t[i]).days;
  auto add = [&](size_t i, const char *setup, double entry, double stop, double target, const std::string &note) {
    if(!(entry > stop && stop > 0)) return;
    out.push_back({setup, i, records::utc_iso(f.t[i]), entry, stop, target, A[i], W[i], W[i] == W[i], note});
  };
  long last_flush = -99;
  for(size_t i = ATR_BARS + 1; i < n; i++) {
    double a = A[i];
    if(!(a > 0) || W[i] != W[i]) continue;
    auto same_day = [&](size_t j) { return dday[j] == dday[i]; };
    if(o[i] - l[i] >= 3 * a) {
      double st = l[i] - 0.5 * a;
      add(i, "flush", c[i], st, c[i] + (c[i] - st), "fell " + py::f((o[i] - l[i]) / a, 1) + " ATR");
    }
    long lo_j = std::max<long>(last_flush + 1, (long)i - 6);
    for(long j = lo_j; j < (long)i; j++) {
      if(same_day((size_t)j) && A[j] > 0 && W[j] == W[j] && W[j] - l[j] >= 1.5 * A[j]) {
        bool below = true;
        for(long k = j; k < (long)i; k++) if(!(c[k] <= W[k])) below = false;
        if(c[i] > W[i] && below) {
          double low = l[j];
          for(long k = j; k <= (long)i; k++) if(l[k] < low || low != low) low = l[k];
          add(i, "flush_reclaim", c[i], low, c[i] + (c[i] - low), "flush " + std::to_string(i - j) + " bars before");
          last_flush = (long)i;
        }
        break;
      }
    }
    size_t k = 0;
    while(i >= k + 1 && same_day(i - k - 1) && c[i - k - 1] > W[i - k - 1] && l[i - k - 1] - W[i - k - 1] <= 0.5 * a && k < 8) k++;
    if(k >= 3) {
      double hi = h[i - k], lo = l[i - k];
      for(size_t q = i - k; q < i; q++) { if(h[q] > hi) hi = h[q]; if(l[q] < lo) lo = l[q]; }
      if(c[i] > hi && c[i - 1] <= hi) add(i, "vwap_hold_break", c[i], lo, c[i] + (c[i] - lo), "held " + std::to_string(k) + " bars");
    }
    if(H7[i] == H7[i] && VA[i] == VA[i] && c[i] > H7[i] && c[i - 1] <= H7[i] && v[i] >= 2 * VA[i])
      add(i, "range_breakout", c[i], c[i] - 1.5 * a, c[i] + 3 * a, "volume " + py::f(v[i] / VA[i], 1) + "x");
  }
  return out;
}

struct Outcome { double ret_4h, ret_12h, mae, mfe; std::string first; };

inline bool outcome(const Frame &f, const Detection &d, Outcome &res, size_t horizon = 12) {
  size_t i = d.i;
  if(i + horizon >= f.size()) return false;
  double e = d.entry;
  double lo = INFINITY, hi = -INFINITY;
  for(size_t k = i + 1; k <= i + horizon; k++) { lo = std::min(lo, f.low[k]); hi = std::max(hi, f.high[k]); }
  res.ret_4h = f.close[i + 4] / e - 1; res.ret_12h = f.close[i + horizon] / e - 1;
  res.mae = lo / e - 1; res.mfe = hi / e - 1; res.first = "neither";
  for(size_t k = i + 1; k <= i + horizon; k++) {
    if(f.low[k] <= d.stop) { res.first = "stop"; break; }
    if(f.high[k] >= d.target) { res.first = "target"; break; }
  }
  return true;
}

// study.collect: detections with outcomes across coins (frames in order), the BTC regime at each
inline std::vector<Obj> collect(const std::vector<std::pair<std::string, Frame>> &frames, const Frame *btc) {
  std::vector<Obj> rows;
  for(auto &pf : frames) {
    const Frame &f = pf.second;
    for(auto &d : detect(f)) {
      Outcome res;
      if(!outcome(f, d, res)) continue;
      std::string reg = "btc_flat";
      if(btc && btc->size()) {
        int64_t t = f.t[d.i];
        size_t m = 0;
        while(m < btc->size() && btc->t[m] <= t) m++;
        if(m > 24) {
          double ch = btc->close[m - 1] / btc->close[m - 25] - 1;
          reg = ch <= -0.02 ? "btc_down" : ch >= 0.02 ? "btc_up" : "btc_flat";
        }
      }
      Obj r = Obj::new_dict();
      r.set("setup", Obj::str(d.setup)); r.set("time", Obj::str(d.time)); r.set("entry", Obj::number(d.entry)); r.set("stop", Obj::number(d.stop));
      r.set("target", Obj::number(d.target)); r.set("atr", Obj::number(d.atr)); r.set("vwap", d.has_vwap ? Obj::number(d.vwap) : Obj::none());
      r.set("note", Obj::str(d.note)); r.set("product_id", Obj::str(pf.first)); r.set("regime", Obj::str(reg));
      r.set("ret_4h", Obj::number(res.ret_4h)); r.set("ret_12h", Obj::number(res.ret_12h)); r.set("mae", Obj::number(res.mae));
      r.set("mfe", Obj::number(res.mfe)); r.set("first", Obj::str(res.first));
      rows.push_back(r);
    }
  }
  return rows;
}

inline Obj mean_of(const std::vector<double> &xs) {
  if(xs.empty()) return Obj::none();
  py::Sum s;
  for(double x : xs) s.add(x);
  return Obj::number(s.value() / (double)xs.size());
}

inline Obj stats(const std::vector<const Obj *> &rows) {
  std::vector<double> win, r4, r12, mae, mfe, tf, sf;
  for(auto *r : rows) {
    double x = r->get("ret_12h")->num();
    win.push_back(x > WIN ? 1.0 : 0.0); r4.push_back(r->get("ret_4h")->num()); r12.push_back(x);
    mae.push_back(r->get("mae")->num()); mfe.push_back(r->get("mfe")->num());
    tf.push_back(r->get("first")->text() == "target" ? 1.0 : 0.0); sf.push_back(r->get("first")->text() == "stop" ? 1.0 : 0.0);
  }
  Obj o = Obj::new_dict();
  o.set("n", Obj::integer((long long)rows.size())); o.set("win_rate", mean_of(win)); o.set("avg_4h", mean_of(r4)); o.set("avg_12h", mean_of(r12));
  o.set("avg_mae", mean_of(mae)); o.set("avg_mfe", mean_of(mfe)); o.set("target_first", mean_of(tf)); o.set("stop_first", mean_of(sf));
  return o;
}

inline Obj summarize(const std::vector<Obj> &rows) {
  Obj out = Obj::new_dict();
  for(auto s : SETUPS) {
    std::vector<const Obj *> mine;
    for(auto &r : rows) if(r.get("setup")->text() == s) mine.push_back(&r);
    Obj st = stats(mine);
    Obj by = Obj::new_dict();
    for(auto g : {"btc_down", "btc_flat", "btc_up"}) {
      std::vector<const Obj *> x;
      for(auto *r : mine) if(r->get("regime")->text() == g) x.push_back(r);
      by.set(g, stats(x));
    }
    st.set("by_regime", by);
    out.set(s, st);
  }
  return out;
}

inline std::vector<std::string> narrative(const Obj &summary) {
  std::vector<std::string> lines;
  for(auto &kv : summary.dict) {
    std::string w = words(kv.first);
    w[0] = (char)toupper((unsigned char)w[0]);
    const Obj &st = kv.second;
    if(!st.get("n")->i) { lines.push_back(w + ": no cases yet."); continue; }
    lines.push_back(w + ": " + std::to_string(st.get("n")->i) + " cases, " + py::f(100 * st.get("win_rate")->num(), 0) + "% up after 12 hours (average " +
                    py::f(100 * st.get("avg_12h")->num(), 2, true) + "%), target before stop " + py::f(100 * st.get("target_first")->num(), 0) +
                    "%, worst move " + py::f(100 * st.get("avg_mae")->num(), 2) + "% on average.");
  }
  return lines;
}

// oca_db/feeds/patterns.py: PatternDay > PatternDetection > PatternOutcome by the OCA day of the detection bar
inline std::vector<std::pair<std::string, std::vector<Obj>>> feed_objects(const std::vector<Obj> &rows) {
  using ocadb::feeds::make;
  std::map<int64_t, std::vector<std::pair<int64_t, const Obj *>>> by_day;
  for(auto &r : rows) {
    int64_t t = records::parse_utc(r.get("time")->text());
    by_day[clock::oca_day(t)].push_back({t, &r});
  }
  std::vector<std::pair<std::string, std::vector<Obj>>> out;
  for(auto &kv : by_day) {
    std::string day = clock::day_string(kv.first), root = "patterns:" + day;
    std::vector<Obj> objs;
    objs.push_back(make("PatternDay", root, "", kv.second[0].first, "oca_patterns",
                        {{"day", Obj::str(day)}, {"detections", Obj::integer((long long)kv.second.size())}},
                        std::to_string(kv.second.size()) + " setups detected on " + day + "."));
    for(auto &tr : kv.second) {
      const Obj &r = *tr.second;
      std::string did = root + ":" + r.get("setup")->text() + ":" + r.get("product_id")->text() + ":" + r.get("time")->text();
      const Obj *vw = r.get("vwap"), *rg = r.get("regime"), *nt = r.get("note");
      objs.push_back(make("PatternDetection", did, root, tr.first, "oca_patterns",
                          {{"setup", *r.get("setup")}, {"product_id", *r.get("product_id")}, {"bar_time", *r.get("time")}, {"entry", *r.get("entry")},
                           {"stop", *r.get("stop")}, {"target", *r.get("target")}, {"atr", *r.get("atr")}, {"vwap", vw ? *vw : Obj::none()},
                           {"regime", rg ? *rg : Obj::str("")}, {"note", nt ? *nt : Obj::str("")}},
                          r.get("product_id")->text() + " " + r.get("setup")->text() + " at " + r.get("time")->text() + ": entry " + r.get("entry")->pystr() +
                              ", stop " + r.get("stop")->pystr() + ", target " + r.get("target")->pystr() + " (" + (nt ? nt->text() : "") + ")."));
      if(r.get("ret_12h"))
        objs.push_back(make("PatternOutcome", did + ":outcome", did, tr.first, "oca_patterns",
                            {{"ret_4h", *r.get("ret_4h")}, {"ret_12h", *r.get("ret_12h")}, {"mae", *r.get("mae")}, {"mfe", *r.get("mfe")}, {"first", *r.get("first")}},
                            "After 12 hours " + py::f(100 * r.get("ret_12h")->num(), 2, true) + "% (worst " + py::f(100 * r.get("mae")->num(), 2, true) +
                                "%, best " + py::f(100 * r.get("mfe")->num(), 2, true) + "%); " + r.get("first")->text() + " first."));
    }
    out.push_back({day, objs});
  }
  return out;
}

}  // namespace patterns
}  // namespace oca

#endif  // __OCA_PATTERNS_PATTERNS_H__
