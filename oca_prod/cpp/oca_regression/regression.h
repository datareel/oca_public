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
// regression.h: how far the CIP picks miss, by the day's time blocks (Asia, Europe, US, US evening, Asia evening), and
// the bounded corrections that close the gap (oca_public python/oca_regression store.py, cip_model.py, apply.py and
// backtest.py's twin; OSA's regression carried over to 24/7 crypto). Every measured error is shrunk by n / (n + 20) and
// capped; it measures how a repeating setup misses, it never forecasts a price. Nothing applies the corrections to a
// live list: dev cores and the backtest use them until personal turns them on. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_REGRESSION_REGRESSION_H__
#define __OCA_REGRESSION_REGRESSION_H__

#include <dirent.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "py_fmt.h"
#include "py_json.h"
#include "pyobj.h"

namespace oca {
namespace regression {

namespace rfs = std::filesystem;
using py::Obj;
using opt = std::optional<double>;

static const int SCHEMA = 1;
static const double MAX_AGE_HOURS = 36.0;
static const size_t HISTORY_KEEP = 200;
static const double WIN = 0.002, K = 20.0;
static const int LOOKBACK_DAYS = 30, MIN_FEATURE_PICKS = 30;
static const double NO_ENTRY_TARGET = 0.35, T1_TARGET = 0.55, STOP_TARGET = 0.25;
static const char *BLOCKS[5] = {"Asia", "Europe", "US", "US evening", "Asia evening"};
struct Caps {
  double score_down = -10.0, score_up = 5.0, feature_each = 4.0, feature_total = 8.0, total = 12.0, total_up = 5.0;
  double dip[2] = {0.70, 1.15}, target[2] = {0.80, 1.15}, stop[2] = {0.90, 1.20};
  double block_down = -6.0, block_up = 3.0;
};
static const Caps CAPS;

inline Obj caps_obj() {   // CIP fit 'caps' (CAPS dict, tuples as lists)
  Obj c = Obj::new_dict();
  auto pair = [](double a, double b) { Obj l = Obj::new_list(); l.push(Obj::number(a)); l.push(Obj::number(b)); return l; };
  c.set("score_down", Obj::number(CAPS.score_down)); c.set("score_up", Obj::number(CAPS.score_up));
  c.set("feature_each", Obj::number(CAPS.feature_each)); c.set("feature_total", Obj::number(CAPS.feature_total));
  c.set("total", Obj::number(CAPS.total)); c.set("total_up", Obj::number(CAPS.total_up));
  c.set("dip", pair(0.70, 1.15)); c.set("target", pair(0.80, 1.15)); c.set("stop", pair(0.90, 1.20));
  c.set("block_down", Obj::number(CAPS.block_down)); c.set("block_up", Obj::number(CAPS.block_up));
  return c;
}

// ---- store.py statistics ----
inline double shrink(long n, double k) { return n > 0 ? (double)n / ((double)n + k) : 0.0; }
inline double clamp(double x, double lo, double hi) { double m = hi < x ? hi : x; return lo >= m ? lo : m; }   // max(lo, min(hi, x))

// num(value): float(value), None for NaN / inf / what is not a number
inline opt num(const Obj *v) {
  if(!v) return std::nullopt;
  double f;
  switch(v->kind) {
    case Obj::BOOL: f = v->b ? 1.0 : 0.0; break;
    case Obj::INT: f = (double)v->i; break;
    case Obj::FLOAT: f = v->f; break;
    case Obj::STR: {
      std::string s = v->s;
      while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
      size_t a = 0;
      while(a < s.size() && isspace((unsigned char)s[a])) a++;
      s = s.substr(a);
      if(s.empty()) return std::nullopt;
      char *e;
      f = strtod(s.c_str(), &e);
      if(*e) return std::nullopt;
      break;
    }
    default: return std::nullopt;
  }
  if(std::isnan(f) || std::isinf(f)) return std::nullopt;
  return f;
}
inline opt num(const Obj &r, const char *k) { return num(r.get(k)); }

inline opt mean(const std::vector<opt> &values) {
  py::Sum s;
  size_t n = 0;
  for(auto &v : values) if(v) { s.add(*v); n++; }
  if(!n) return std::nullopt;
  return s.value() / (double)n;
}
inline opt mean(const std::vector<double> &values) {
  if(values.empty()) return std::nullopt;
  py::Sum s;
  for(double v : values) s.add(v);
  return s.value() / (double)values.size();
}

inline double pysum(const std::vector<double> &v) { py::Sum s; for(double x : v) s.add(x); return s.value(); }

// Ridge regression coefficients (no intercept), Gaussian elimination with partial pivoting (store.ridge)
inline std::vector<double> ridge(const std::vector<std::vector<double>> &rows, const std::vector<double> &y, double lam) {
  size_t k = rows.empty() ? 0 : rows[0].size();
  if(!k) return {};
  std::vector<std::vector<double>> a(k, std::vector<double>(k));
  std::vector<double> b(k);
  for(size_t i = 0; i < k; i++) {
    for(size_t j = 0; j < k; j++) {
      py::Sum s;
      for(auto &r : rows) s.add(r[i] * r[j]);
      a[i][j] = s.value() + (i == j ? lam : 0.0);
    }
    py::Sum s;
    for(size_t r = 0; r < rows.size() && r < y.size(); r++) s.add(rows[r][i] * y[r]);
    b[i] = s.value();
  }
  for(size_t c = 0; c < k; c++) {
    size_t p = c;
    for(size_t i = c + 1; i < k; i++) if(std::fabs(a[i][c]) > std::fabs(a[p][c])) p = i;
    if(std::fabs(a[p][c]) < 1e-12) return std::vector<double>(k, 0.0);
    std::swap(a[c], a[p]); std::swap(b[c], b[p]);
    for(size_t i = c + 1; i < k; i++) {
      double f = a[i][c] / a[c][c];
      for(size_t j = c; j < k; j++) a[i][j] -= f * a[c][j];
      b[i] -= f * b[c];
    }
  }
  std::vector<double> x(k, 0.0);
  for(size_t ii = k; ii-- > 0;) {
    py::Sum s;
    for(size_t j = ii + 1; j < k; j++) s.add(a[ii][j] * x[j]);
    x[ii] = (b[ii] - s.value()) / a[ii][ii];
  }
  return x;
}

inline Obj finding(const std::string &severity, const std::string &area, const std::string &text,
                   const std::vector<std::pair<std::string, Obj>> &numbers = {}) {
  Obj f = Obj::new_dict();
  f.set("severity", Obj::str(severity)); f.set("area", Obj::str(area)); f.set("text", Obj::str(text));
  for(auto &kv : numbers) f.set(kv.first, kv.second);
  return f;
}

// ---- cip_model.py ----
typedef std::function<opt(const Obj &)> Reader;
inline const std::vector<std::pair<std::string, Reader>> &FEATURES() {
  static const std::vector<std::pair<std::string, Reader>> f = {
      {"RVOL", [](const Obj &x) -> opt { opt r = num(x, "RVOL"); double v = r ? *r : 0.0; return std::log1p(v > 0.0 ? v : 0.0); }},
      {"ATR_Pct", [](const Obj &x) { return num(x, "ATR_Pct"); }},
      {"Runup_P70", [](const Obj &x) { return num(x, "Runup_P70"); }},
      {"Gain_To_Peak_Pct", [](const Obj &x) { return num(x, "Gain_To_Peak_Pct"); }},
      {"Reward_Risk", [](const Obj &x) { return num(x, "Reward_Risk"); }},
      {"Change_24h", [](const Obj &x) { return num(x, "Change_24h"); }},
      {"Spread_Pct", [](const Obj &x) { return num(x, "Spread_Pct"); }},
      {"Warning_Count", [](const Obj &x) { return num(x, "Warning_Count"); }},
      {"High_Collapse_Risk", [](const Obj &x) -> opt { const Obj *v = x.get("Collapse_Risk"); return v && v->kind == Obj::STR && v->s == "High" ? 1.0 : 0.0; }},
      {"In_Peak", [](const Obj &x) -> opt { const Obj *v = x.get("Peak_State"); return v && v->kind == Obj::STR && v->s == "in" ? 1.0 : 0.0; }},
      {"Weekend", [](const Obj &x) -> opt {
         const Obj *v = x.get("Weekend");
         bool w = v && ((v->kind == Obj::BOOL && v->b) || (v->kind == Obj::STR && (v->s == "True" || v->s == "true")) ||
                        (v->kind == Obj::INT && v->i == 1) || (v->kind == Obj::FLOAT && v->f == 1.0));
         return w ? 1.0 : 0.0;
       }}};
  return f;
}
inline std::string feature_words(const std::string &n) {
  static const std::map<std::string, std::string> w = {
      {"RVOL", "relative volume"}, {"ATR_Pct", "hourly range (ATR %)"}, {"Runup_P70", "typical runup"}, {"Gain_To_Peak_Pct", "gain to the peak target"},
      {"Reward_Risk", "reward / risk"}, {"Change_24h", "24 hour change"}, {"Spread_Pct", "spread"}, {"Warning_Count", "warnings"},
      {"High_Collapse_Risk", "high collapse risk"}, {"In_Peak", "starting inside the peak window"}, {"Weekend", "weekend days"}};
  return w.at(n);
}

inline std::string td_of(const Obj &r) { const Obj *v = r.get("trading_day"); return v ? v->pystr() : "None"; }
inline bool truthy(const Obj *v) { return v && v->truthy() && !(v->kind == Obj::FLOAT && std::isnan(v->f)); }

inline std::vector<Obj> read_jsonl(const std::string &path) {
  std::vector<Obj> out;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) {
    try { Obj o = py::loads(line); if(o.kind == Obj::DICT) out.push_back(o); } catch(...) {}
  }
  return out;
}

// _load: the records of the last `lookback` days (or of `days`), up to `until`
inline std::vector<Obj> load(const std::string &path, const std::vector<std::string> *days, int lookback = LOOKBACK_DAYS, const std::string &until = "") {
  std::vector<Obj> out = read_jsonl(path);
  if(!until.empty()) {
    std::vector<Obj> k;
    for(auto &r : out) if(td_of(r) <= until) k.push_back(r);
    out = k;
  }
  std::set<std::string> keep;
  if(days) keep.insert(days->begin(), days->end());
  else {
    std::set<std::string> all;
    for(auto &r : out) if(truthy(r.get("trading_day"))) all.insert(r.get("trading_day")->pystr());
    int n = 0;
    for(auto it = all.rbegin(); it != all.rend() && n < lookback; ++it, ++n) keep.insert(*it);
  }
  std::vector<Obj> res;
  for(auto &r : out) { const Obj *t = r.get("trading_day"); if(t && t->kind != Obj::NONE && keep.count(t->pystr())) res.push_back(r); }
  return res;
}

inline Obj features_of(const Obj &r) { const Obj *f = r.get("features"); return f && f->truthy() && f->kind == Obj::DICT ? *f : Obj::new_dict(); }

inline opt raw_score(const Obj &r) {
  Obj f = features_of(r);
  const Obj *ps = r.get("predicted_score");
  opt s = ps && ps->kind != Obj::NONE ? num(ps) : num(f, "Day_Trade_Score");
  if(!s) return std::nullopt;
  opt adj = num(f, "Regression_Adj");
  return *s - (adj && *adj != 0 ? *adj : 0.0);
}

inline Obj O(const opt &v) { return v ? Obj::number(*v) : Obj::none(); }

struct Pick { bool entered, stopped; long long targets_hit; opt net_pct, raw; Obj features; };

inline long long ival(const Obj *v) {   // (x or 0) as an int count
  if(!v) return 0;
  if(v->kind == Obj::INT) return v->i;
  if(v->kind == Obj::FLOAT) return std::isnan(v->f) ? 1 : (long long)v->f;
  if(v->kind == Obj::BOOL) return v->b ? 1 : 0;
  return 0;
}

inline Obj level_factors(const std::vector<Pick> &picks) {
  std::vector<const Pick *> entered;
  for(auto &p : picks) if(p.entered) entered.push_back(&p);
  long n_pick = (long)picks.size(), n_ent = (long)entered.size();
  opt no_entry = n_pick ? opt(1 - (double)n_ent / (double)n_pick) : std::nullopt;
  long t1c = 0, sc = 0;
  for(auto *p : entered) { if(p->targets_hit >= 1) t1c++; if(p->stopped) sc++; }
  opt t1 = n_ent ? opt((double)t1c / (double)n_ent) : std::nullopt, stopped = n_ent ? opt((double)sc / (double)n_ent) : std::nullopt;
  double wp = shrink(n_pick, K), we = shrink(n_ent, K);
  double dip = no_entry ? clamp(1 - wp * (*no_entry - NO_ENTRY_TARGET) * 0.8, CAPS.dip[0], CAPS.dip[1]) : 1.0;
  double target = t1 ? clamp(1 + we * (*t1 - T1_TARGET) * 0.6, CAPS.target[0], CAPS.target[1]) : 1.0;
  double stop = stopped ? clamp(1 + we * (*stopped - STOP_TARGET) * 0.6, CAPS.stop[0], CAPS.stop[1]) : 1.0;
  Obj o = Obj::new_dict();
  o.set("n_picks", Obj::integer(n_pick)); o.set("n_entered", Obj::integer(n_ent)); o.set("no_entry_rate", O(no_entry));
  o.set("t1_rate", O(t1)); o.set("stop_rate", O(stopped)); o.set("dip_factor", Obj::number(py::round(dip, 4)));
  o.set("target_factor", Obj::number(py::round(target, 4))); o.set("stop_factor", Obj::number(py::round(stop, 4)));
  return o;
}

inline Obj fit_list(const std::vector<Obj> &records) {
  std::vector<Pick> picks;
  for(auto &r : records)
    picks.push_back({truthy(r.get("entered")), truthy(r.get("stopped")), ival(r.get("targets_hit")), num(r, "net_pct"), raw_score(r), features_of(r)});
  Obj out = level_factors(picks);
  std::vector<const Pick *> entered;
  for(auto &p : picks) if(p.entered && p.net_pct && p.raw) entered.push_back(&p);
  long n = (long)entered.size();
  std::vector<double> wins, promised, nets;
  for(auto *p : entered) { wins.push_back(*p->net_pct > WIN ? 1.0 : 0.0); promised.push_back(*p->raw / 100); nets.push_back(*p->net_pct); }
  opt win_rate = mean(wins), prom = mean(promised);
  double offset = n ? clamp(100 * shrink(n, K) * (*win_rate - *prom) * 0.5, CAPS.score_down, CAPS.score_up) : 0.0;
  out.set("win_rate", O(win_rate)); out.set("promised_win_rate", O(prom)); out.set("avg_net_pct", O(mean(nets)));
  out.set("score_offset", Obj::number(py::round(offset, 2))); out.set("features", Obj::new_dict()); out.set("features_active", Obj::boolean(false));
  if(n >= 3) {
    struct Col { std::string name; std::vector<double> vals; double mu, sd; };
    std::vector<Col> cols;
    for(auto &fr : FEATURES()) {
      std::vector<opt> vals;
      for(auto *p : entered) vals.push_back(fr.second(p->features));
      std::vector<double> known;
      for(auto &v : vals) if(v) known.push_back(*v);
      opt m = mean(known);
      double mu = m && *m != 0 ? *m : 0.0;
      double sd = 0.0;
      if(!known.empty()) {
        std::vector<double> sq;
        for(double v : known) sq.push_back(std::pow(v - mu, 2));
        opt ms = mean(sq);
        sd = std::sqrt(ms && *ms != 0 ? *ms : 0.0);
      }
      Col c{fr.first, {}, mu, sd};
      for(auto &v : vals) c.vals.push_back(v ? *v : mu);
      cols.push_back(c);
    }
    std::vector<Col> kept;
    for(auto &c : cols) if(c.sd > 1e-9) kept.push_back(c);
    if(!kept.empty()) {
      std::vector<std::vector<double>> X(n);
      for(long i = 0; i < n; i++) for(auto &c : kept) X[i].push_back((c.vals[i] - c.mu) / c.sd);
      std::vector<double> resid;
      for(long i = 0; i < n; i++) resid.push_back(wins[i] - *entered[i]->raw / 100);
      opt rmo = mean(resid);
      double rm = rmo && *rmo != 0 ? *rmo : 0.0;
      std::vector<double> y;
      for(double r : resid) y.push_back(r - rm);
      std::vector<double> beta = ridge(X, y, 20.0 + 0.5 * n);
      bool use = n >= MIN_FEATURE_PICKS;
      Obj feats = Obj::new_dict();
      for(size_t i = 0; i < kept.size(); i++) {
        double b = beta[i];
        double pts = use ? clamp(100 * 0.5 * b, -CAPS.feature_each, CAPS.feature_each) : 0.0;
        Obj f = Obj::new_dict();
        f.set("mean", Obj::number(py::round(kept[i].mu, 6))); f.set("sd", Obj::number(py::round(kept[i].sd, 6)));
        f.set("coef", Obj::number(py::round(b, 5))); f.set("points_per_sd", Obj::number(py::round(pts, 3)));
        feats.set(kept[i].name, f);
      }
      out.set("features", feats);
      out.set("features_active", Obj::boolean(use));
    }
  }
  return out;
}

inline Obj fit_blocks(const std::vector<Obj> &records) {
  Obj out = Obj::new_dict();
  for(auto block : BLOCKS) {
    std::vector<const Obj *> rows, entered;
    for(auto &r : records) { const Obj *b = r.get("block"); if(b && b->kind == Obj::STR && b->s == block) rows.push_back(&r); }
    for(auto *r : rows) if(truthy(r->get("entered")) && num(*r, "net_pct")) entered.push_back(r);
    long n = (long)entered.size();
    std::vector<double> nets, wins, stops, in_peak, off_peak;
    for(auto *r : entered) {
      double v = *num(*r, "net_pct");
      nets.push_back(v); wins.push_back(v > WIN ? 1.0 : 0.0); stops.push_back(truthy(r->get("stopped")) ? 1.0 : 0.0);
      (truthy(r->get("in_peak")) ? in_peak : off_peak).push_back(v);
    }
    opt avg = mean(nets);
    double offset = n ? clamp(shrink(n, K) * *avg * 250, CAPS.block_down, CAPS.block_up) : 0.0;
    Obj b = Obj::new_dict();
    b.set("n", Obj::integer((long long)rows.size())); b.set("n_entered", Obj::integer(n));
    b.set("entry_rate", rows.empty() ? Obj::none() : Obj::number((double)n / (double)rows.size()));
    b.set("win_rate", O(mean(wins))); b.set("stop_rate", O(mean(stops))); b.set("in_peak_avg", O(mean(in_peak)));
    b.set("off_peak_avg", O(mean(off_peak))); b.set("avg_net_pct", O(avg)); b.set("score_offset", Obj::number(py::round(offset, 2)));
    out.set(block, b);
  }
  return out;
}

inline double g(const Obj &o, const char *k) { const Obj *v = o.get(k); return v && v->kind != Obj::NONE ? v->num() : 0.0; }
inline bool is_none(const Obj &o, const char *k) { const Obj *v = o.get(k); return !v || v->kind == Obj::NONE; }

inline std::vector<Obj> findings(const Obj &lst, const Obj &blocks) {
  std::vector<Obj> out;
  if(!truthy(lst.get("n_picks"))) return {finding("info", "CIP", "No validated picks yet: no corrections.")};
  if(!is_none(lst, "win_rate") && !is_none(lst, "promised_win_rate")) {
    double gap = g(lst, "win_rate") - g(lst, "promised_win_rate");
    std::string sev = gap < -0.15 ? "high" : gap < -0.05 ? "medium" : "low";
    double so = g(lst, "score_offset");
    out.push_back(finding(sev, "CIP list", "Picks won " + py::f(100 * g(lst, "win_rate"), 0) + "% against the " + py::f(100 * g(lst, "promised_win_rate"), 0) +
                                               "% their scores promise (" + std::to_string(lst.get("n_entered")->i) + " entered): scores " +
                                               (so < 0 ? "lowered" : "raised") + " " + py::f(std::fabs(so), 1) + " points.",
                          {{"gap", Obj::number(py::round(gap, 4))}}));
  }
  if(!is_none(lst, "no_entry_rate") && g(lst, "no_entry_rate") > NO_ENTRY_TARGET + 0.1)
    out.push_back(finding("medium", "CIP list", py::f(100 * g(lst, "no_entry_rate"), 0) + "% of the picks never dipped to the buy: buys moved " +
                                                    py::f(100 * (1 - g(lst, "dip_factor")), 0) + "% closer to the price."));
  if(!is_none(lst, "t1_rate") && std::fabs(g(lst, "t1_rate") - T1_TARGET) > 0.15)
    out.push_back(finding("medium", "CIP list", "Target 1 was hit on " + py::f(100 * g(lst, "t1_rate"), 0) + "% of the entered picks: targets x" +
                                                    py::f(g(lst, "target_factor"), 2) + " of their distance."));
  if(!is_none(lst, "stop_rate") && g(lst, "stop_rate") > STOP_TARGET + 0.15)
    out.push_back(finding("medium", "CIP list", "The stop was hit on " + py::f(100 * g(lst, "stop_rate"), 0) + "% of the entered picks: stops x" +
                                                    py::f(g(lst, "stop_factor"), 2) + " of their distance."));
  std::vector<std::pair<std::string, double>> feats;
  const Obj *fs = lst.get("features");
  if(fs) for(auto &kv : fs->dict) { const Obj *p = kv.second.get("points_per_sd"); if(p && p->truthy()) feats.push_back({kv.first, p->num()}); }
  std::stable_sort(feats.begin(), feats.end(), [](const std::pair<std::string, double> &a, const std::pair<std::string, double> &b) { return a.second < b.second; });
  for(size_t i = 0; i < feats.size() && i < 2; i++)
    if(feats[i].second < -1)
      out.push_back(finding("medium", "CIP list", "Picks with more " + feature_words(feats[i].first) + " did worse than their scores: " +
                                                      py::f(feats[i].second, 1) + " points per standard deviation."));
  if(!feats.empty() && feats.back().second > 1)
    out.push_back(finding("low", "CIP list", "Picks with more " + feature_words(feats.back().first) + " did better than their scores: +" +
                                                 py::f(feats.back().second, 1) + " points per standard deviation."));
  if(fs && fs->truthy() && !truthy(lst.get("features_active")))
    out.push_back(finding("info", "CIP list", "Feature corrections wait for " + std::to_string(MIN_FEATURE_PICKS) + " entered picks (" +
                                                  std::to_string(lst.get("n_entered")->i) + " so far)."));
  for(auto &kv : blocks.dict) {
    const Obj &b = kv.second;
    if(!truthy(b.get("n_entered"))) continue;
    double avg = g(b, "avg_net_pct");
    std::string sev = avg < -0.01 ? "high" : avg < 0 ? "medium" : "low";
    out.push_back(finding(sev, "CIP " + kv.first + " block", kv.first + " block trades averaged " + py::f(100 * avg, 1, true) + "% (" +
                                                                std::to_string(b.get("n_entered")->i) + " entered, " + py::f(100 * g(b, "win_rate"), 0) +
                                                                "% won): block scores " + py::f(g(b, "score_offset"), 1, true) + " points."));
  }
  return out;
}

// aware(now).isoformat(timespec='seconds') in this machine's zone (US Eastern on the workstation)
inline std::string stamp_now(int64_t now) {
  struct tm lt;
  time_t t = (time_t)now;
  localtime_r(&t, &lt);
  char b[64];
  strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%S", &lt);
  long off = lt.tm_gmtoff;
  char z[16];
  snprintf(z, sizeof(z), "%c%02ld:%02ld", off < 0 ? '-' : '+', std::labs(off) / 3600, (std::labs(off) % 3600) / 60);
  return std::string(b) + z;
}

inline Obj fit(const std::string &data_dir, int64_t now, const std::string &until = "", int lookback = LOOKBACK_DAYS) {
  std::string v = data_dir + "/screeners/cip/validation";
  std::vector<Obj> records = load(v + "/learning.jsonl", nullptr, lookback, until);
  std::set<std::string> ds;
  for(auto &r : records) ds.insert(r.get("trading_day")->pystr());
  std::vector<std::string> days(ds.begin(), ds.end());
  std::vector<Obj> blocks = load(v + "/learning_blocks.jsonl", &days);
  Obj lst = fit_list(records), blk = fit_blocks(blocks);
  Obj inputs = Obj::new_dict();
  inputs.set("picks", Obj::integer((long long)records.size())); inputs.set("days", Obj::integer((long long)days.size()));
  inputs.set("first_day", days.empty() ? Obj::none() : Obj::str(days.front())); inputs.set("last_day", days.empty() ? Obj::none() : Obj::str(days.back()));
  inputs.set("block_trades", Obj::integer((long long)blocks.size()));
  Obj out = Obj::new_dict();
  out.set("generated", Obj::str(stamp_now(now))); out.set("caps", caps_obj()); out.set("inputs", inputs); out.set("list", lst); out.set("blocks", blk);
  Obj fl = Obj::new_list();
  for(auto &f : findings(lst, blk)) fl.push(f);
  out.set("findings", fl);
  return out;
}

// ---- apply.py ----
inline std::pair<double, std::vector<std::string>> score_adjustment(const Obj &fit, const Obj &features) {
  const Obj *lp = fit.get("list");
  Obj lst = lp && lp->truthy() ? *lp : Obj::new_dict();
  double adj = truthy(lst.get("score_offset")) ? lst.get("score_offset")->num() : 0.0;
  std::vector<std::string> why;
  if(adj) why.push_back("list bias " + py::f(adj, 1, true));
  if(truthy(lst.get("features_active"))) {
    double total = 0.0;
    const Obj *fs = lst.get("features");
    for(auto &fr : FEATURES()) {
      const Obj *f = fs ? fs->get(fr.first) : nullptr;
      opt v = fr.second(features);
      if(!f || !f->truthy() || !v || !truthy(f->get("sd"))) continue;
      double pts = clamp((*v - f->get("mean")->num()) / f->get("sd")->num(), -2.0, 2.0) * f->get("points_per_sd")->num();
      total += pts;
      if(std::fabs(pts) >= 0.5) why.push_back(fr.first + " " + py::f(pts, 1, true));
    }
    adj += clamp(total, -CAPS.feature_total, CAPS.feature_total);
  }
  adj = clamp(adj, -CAPS.total, CAPS.total_up);
  return {py::round(adj, 2), why};
}

// ---- backtest.py ----
inline std::vector<double> ranks(const std::vector<double> &xs) {
  std::vector<size_t> order(xs.size());
  for(size_t i = 0; i < xs.size(); i++) order[i] = i;
  std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return xs[a] < xs[b]; });
  std::vector<double> r(xs.size(), 0.0);
  size_t i = 0;
  while(i < order.size()) {
    size_t j = i;
    while(j + 1 < order.size() && xs[order[j + 1]] == xs[order[i]]) j++;
    for(size_t k = i; k <= j; k++) r[order[k]] = (double)(i + j) / 2;
    i = j + 1;
  }
  return r;
}

inline opt spearman(const std::vector<double> &a, const std::vector<double> &b) {
  if(a.size() < 3) return std::nullopt;
  std::vector<double> ra = ranks(a), rb = ranks(b);
  double ma = *mean(ra), mb = *mean(rb);
  py::Sum cov, sa, sb;
  for(size_t i = 0; i < ra.size() && i < rb.size(); i++) cov.add((ra[i] - ma) * (rb[i] - mb));
  for(double x : ra) sa.add(std::pow(x - ma, 2));
  for(double y : rb) sb.add(std::pow(y - mb, 2));
  double va = std::pow(sa.value(), 0.5), vb = std::pow(sb.value(), 0.5);
  if(!(va && vb)) return std::nullopt;
  return cov.value() / (va * vb);
}

inline Obj backtest(const std::string &data_dir, int warmup = 7) {
  std::vector<Obj> rows = read_jsonl(data_dir + "/screeners/cip/validation/learning.jsonl");
  std::set<std::string> ds;
  for(auto &r : rows) ds.insert(r.get("trading_day")->pystr());
  std::vector<std::string> days(ds.begin(), ds.end());
  std::vector<double> raw, cor, net;
  long tested = 0;
  for(size_t i = 0; i < days.size(); i++) {
    if((int)i < warmup) continue;
    Obj f = fit(data_dir, 0, days[i - 1]);
    for(auto &r : rows) {
      if(r.get("trading_day")->pystr() != days[i] || !truthy(r.get("entered")) || !num(r, "net_pct")) continue;
      opt s = raw_score(r);
      if(!s) continue;
      double adj = score_adjustment(f, features_of(r)).first;
      raw.push_back(*s); cor.push_back(*s + adj); net.push_back(*num(r, "net_pct"));
    }
    tested++;
  }
  auto top_half = [&](const std::vector<double> &scores) -> opt {
    if(scores.empty()) return std::nullopt;
    std::vector<double> s = scores;
    std::sort(s.begin(), s.end());
    double cut = s[s.size() / 2];
    std::vector<double> w;
    for(size_t i = 0; i < scores.size(); i++) if(scores[i] >= cut) w.push_back(net[i] > WIN ? 1.0 : 0.0);
    return mean(w);
  };
  std::vector<double> wins;
  for(double n : net) wins.push_back(n > WIN ? 1.0 : 0.0);
  Obj out = Obj::new_dict();
  out.set("days", Obj::integer((long long)days.size())); out.set("tested_days", Obj::integer(tested));
  out.set("tested_picks", Obj::integer((long long)net.size())); out.set("spearman_raw", O(spearman(raw, net)));
  out.set("spearman_corrected", O(spearman(cor, net))); out.set("top_half_win_raw", O(top_half(raw)));
  out.set("top_half_win_corrected", O(top_half(cor))); out.set("win_rate_all", O(mean(wins)));
  return out;
}

// ---- store.py: corrections files ----
inline std::string model_dir(const std::string &data_dir, const std::string &model) { return data_dir + "/var/oca_regression/" + model; }

inline Obj sorted_keys(const Obj &o) {
  Obj r = o;
  if(r.kind == Obj::DICT) {
    for(auto &kv : r.dict) kv.second = sorted_keys(kv.second);
    std::stable_sort(r.dict.begin(), r.dict.end(), [](const std::pair<std::string, Obj> &a, const std::pair<std::string, Obj> &b) { return a.first < b.first; });
  } else if(r.kind == Obj::LIST) for(auto &x : r.list) x = sorted_keys(x);
  return r;
}

inline std::string short_host() {
  const char *e = getenv("OCA_REGRESSION_HOST");     // tests
  if(e && *e) return e;
  char h[256] = {0};
  gethostname(h, sizeof(h) - 1);
  std::string s = h;
  return s.substr(0, s.find('.'));
}

// Write a fit's corrections (and a history copy) whole: readers never see half a file
inline std::string write(const std::string &data_dir, const std::string &model, const Obj &doc_in) {
  Obj doc = Obj::new_dict();
  doc.set("schema", Obj::integer(SCHEMA)); doc.set("model", Obj::str(model)); doc.set("host", Obj::str(short_host()));
  for(auto &kv : doc_in.dict) doc.set(kv.first, kv.second);
  std::string folder = model_dir(data_dir, model);
  rfs::create_directories(folder + "/history");
  std::string text = sorted_keys(doc).dumps(1);
  std::string path = folder + "/corrections.json", tmp = folder + "/.corrections." + std::to_string(getpid()) + ".tmp";
  { std::ofstream f(tmp, std::ios::binary); f << text; }
  rfs::rename(tmp, path);
  std::string gen = doc.get("generated") ? doc.get("generated")->pystr() : "";
  std::string st;
  for(char c : gen) { if(c == ':' || c == '-') continue; st += c == 'T' ? '_' : c; }
  st = st.substr(0, 15);
  if(st.empty()) st = "fit";
  { std::ofstream f(folder + "/history/" + st + ".json", std::ios::binary); f << text; }
  std::vector<std::string> old;
  for(auto &e : rfs::directory_iterator(folder + "/history")) if(e.path().extension() == ".json") old.push_back(e.path().string());
  std::sort(old.begin(), old.end());
  for(size_t i = 0; i + HISTORY_KEEP < old.size(); i++) { std::error_code ec; rfs::remove(old[i], ec); }
  return path;
}

}  // namespace regression
}  // namespace oca

#endif  // __OCA_REGRESSION_REGRESSION_H__
