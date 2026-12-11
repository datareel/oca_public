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
// cone.h: the crypto forecast cone (oca_public python/oca_cone spec.py + fit.py's twin, the same steps in the same
// order so forecast_model.json is byte-equal): for each CIP pick at its list's run time, the 10-90% / 25-75% bands
// and the median of the log return at 1, 4 and 12 hours and to the 23:55 ET flatten. The base is the coin's hourly
// volatility (a random walk); band factors and a BTC-regime lean are fitted on past picks and kept per horizon only
// where a walk-forward backtest shows they beat that base out of sample. It describes how this setup's outcomes
// spread; it is not a price prediction. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CONE_CONE_H__
#define __OCA_CONE_CONE_H__

#include <zlib.h>
#include <dirent.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "py_fmt.h"
#include "py_json.h"
#include "pyobj.h"
#include "trader.h"

namespace oca {
namespace cone {

using py::Obj;

// ---- spec.py ----
static const char *HORIZONS[4] = {"1h", "4h", "12h", "flat"};
static const int NH = 4;
static const double HOURS[3] = {1, 4, 12};
static const char *TAU_KEYS[5] = {"q10", "q25", "q50", "q75", "q90"};
static const double NORMAL_Z[5] = {-1.2815515655446004, -0.6744897501960817, 0.0, 0.6744897501960817, 1.2815515655446004};
static const int RV_BARS = 24;
static const double SIGMA_DEFAULT = 0.01, SIGMA_FLOOR = 0.001;
static const char *REGIMES[3] = {"btc_down", "btc_flat", "btc_up"};
static const double REGIME_CUT = 0.02, CAL_MIN = 0.5, CAL_MAX = 2.5;
static const int MODEL_FORMAT = 1;
// The cone of each model (oca_public spec.MODELS): CIP on hourly bars; TAM and FAM on Coinbase daily bars (UTC days),
// sigma per bar, the baseline z x sigma x sqrt(hours / bar_hours)
struct ModelCfg {
  std::string name;
  std::vector<std::string> horizons;
  std::vector<double> hours;          // per horizon (CIP's 'flat': from the list's time to the flatten)
  int flat = -1;                      // the index of 'flat' (CIP), else -1
  double bar_hours = 1;
  int rv_bars = 24;
  std::string granularity;
  size_t n() const { return horizons.size(); }
};
inline const ModelCfg &model_cfg(const std::string &name) {
  static const ModelCfg cip{"cip", {"1h", "4h", "12h", "flat"}, {1, 4, 12, 0}, 3, 1, 24, "ONE_HOUR"};
  static const ModelCfg tam{"tam", {"1d", "3d", "7d", "14d"}, {24, 72, 168, 336}, -1, 24, 30, "ONE_DAY"};
  static const ModelCfg fam{"fam", {"7d", "30d", "90d"}, {168, 720, 2160}, -1, 24, 90, "ONE_DAY"};
  if(name == "tam") return tam;
  if(name == "fam") return fam;
  if(name == "cip" || name.empty()) return cip;
  throw std::runtime_error("unknown cone model " + name);
}
inline int horizon_index(const ModelCfg &mc, const std::string &h) {
  for(size_t i = 0; i < mc.n(); i++) if(mc.horizons[i] == h) return (int)i;
  return -1;
}
// fit.py
static const double SHRINK_BAND = 50.0, SHRINK_LEAN = 200.0;
static const int SELECT_MIN_N = 30;

inline std::string regime(const double *btc_change) {
  if(!btc_change || *btc_change != *btc_change) return "btc_flat";
  double c = *btc_change;
  return c <= -REGIME_CUT ? "btc_down" : c >= REGIME_CUT ? "btc_up" : "btc_flat";
}

// Volatility per bar: the RMS of the last rv_bars log returns (floored); the default with fewer than 3
inline double sigma(const std::vector<double> &closes, int rv_bars = RV_BARS) {
  std::vector<double> rets;
  for(size_t i = 0; i + 1 < closes.size(); i++) {
    double a = closes[i], b = closes[i + 1];
    if(a != 0 && b != 0 && a > 0 && b > 0) rets.push_back(std::log(b / a));
  }
  if(rets.size() > (size_t)rv_bars) rets.erase(rets.begin(), rets.end() - rv_bars);
  if(rets.size() < 3) return SIGMA_DEFAULT;
  py::Sum s;
  for(double r : rets) s.add(r * r);
  double v = std::sqrt(s.value() / (double)rets.size());
  return v > SIGMA_FLOOR ? v : SIGMA_FLOOR;
}

inline double horizon_hours(int h, double hours_to_flat) { return h == 3 ? std::max(hours_to_flat, 0.25) : HOURS[h]; }
inline double horizon_hours(const ModelCfg &mc, int h, double hours_to_flat) {
  return h == mc.flat ? std::max(hours_to_flat, 0.25) : mc.hours[(size_t)h];
}

inline std::vector<double> baseline(double sig, double hours) {
  double s = sig * std::sqrt(hours);
  std::vector<double> q(5);
  for(int i = 0; i < 5; i++) q[i] = NORMAL_Z[i] * s;
  return q;
}

// The model's selected heads (forecast_model.json)
struct Head {
  bool present = false, has_inner = false, has_outer = false;
  double inner = 1.0, outer = 1.0;
  std::map<std::string, double> lean;
};
struct Model {
  bool present = false;
  Head heads[NH];
};

inline Model model_from(const Obj &m, const ModelCfg &mc = model_cfg("cip")) {
  Model out;
  if(m.kind != Obj::DICT) return out;
  out.present = true;
  const Obj *hs = m.get("heads");
  if(!hs || !hs->truthy()) return out;
  for(int h = 0; h < (int)mc.n(); h++) {
    const Obj *hd = hs->get(mc.horizons[(size_t)h]);
    if(!hd || !hd->truthy()) continue;
    Head &x = out.heads[h];
    x.present = true;
    if(const Obj *v = hd->get("inner")) { x.inner = v->num(); x.has_inner = true; }
    if(const Obj *v = hd->get("outer")) { x.outer = v->num(); x.has_outer = true; }
    const Obj *ln = hd->get("lean");
    if(ln && ln->truthy())
      for(auto &kv : ln->dict) x.lean[kv.first] = kv.second.num();
  }
  return out;
}

// The cone (log-return quantiles) for one horizon: the baseline scaled by the horizon's band factors and shifted
// by the regime's median lean (both 1 / 0 when the model has no selected head for it)
inline std::vector<double> evaluate(const Model &model, double sig, int h, double hours, const std::string &reg, double bar_hours = 1) {
  std::vector<double> q = baseline(sig, hours / bar_hours);
  const Head &head = model.heads[h];
  double inner = head.present ? head.inner : 1.0, outer = head.present ? head.outer : 1.0;
  double lv = 0.0;
  if(head.present) { auto it = head.lean.find(reg); if(it != head.lean.end() && it->second != 0) lv = it->second; }
  double lean = lv * sig * std::sqrt(hours / bar_hours);
  double scale[5] = {outer, inner, 1.0, inner, outer};
  std::vector<double> out(5);
  for(int i = 0; i < 5; i++) out[i] = lean + q[i] * scale[i];
  return out;
}

// ---- fit.py ----
inline std::string read_maybe_gz(const std::string &path) {
  std::string out;
  if(path.size() > 3 && path.compare(path.size() - 3, 3, ".gz") == 0) {
    gzFile g = gzopen(path.c_str(), "rb");
    if(!g) return out;
    char buf[65536];
    int n;
    while((n = gzread(g, buf, sizeof(buf))) > 0) out.append(buf, (size_t)n);
    gzclose(g);
  } else {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    out = ss.str();
  }
  return out;
}

typedef std::vector<std::map<std::string, std::string>> CsvDicts;

inline CsvDicts dict_rows(const std::string &text) {   // csv.DictReader
  CsvDicts out;
  auto rows = trader::csv_rows(text);
  if(rows.empty()) return out;
  for(size_t r = 1; r < rows.size(); r++) {
    std::map<std::string, std::string> d;
    for(size_t c = 0; c < rows[0].size(); c++) d[rows[0][c]] = c < rows[r].size() ? rows[r][c] : "";
    out.push_back(d);
  }
  return out;
}

struct ArchivedList { std::string stamp; CsvDicts rows; };

// {day: (stamp, rows)} of the first list of each day: CIP's plan day; TAM's / FAM's run day (US Eastern)
inline std::map<std::string, ArchivedList> archived_lists(const std::string &folder, const std::string &model = "cip") {
  std::string prefix = model == "cip" ? "cip_daytrade_top10_" : model + "_top10_";
  std::map<std::string, ArchivedList> out;
  std::vector<std::string> names;
  if(DIR *d = opendir(folder.c_str())) {
    while(dirent *e = readdir(d)) {
      std::string n = e->d_name;
      if(n.rfind(prefix, 0) == 0 && n.find(".csv", prefix.size()) != std::string::npos) names.push_back(n);
    }
    closedir(d);
  }
  std::vector<std::string> paths;
  for(auto &n : names) paths.push_back(folder + "/" + n);
  std::sort(paths.begin(), paths.end());
  const std::regex re(prefix + R"((\d{8}_\d{6})\.csv(?:\.gz)?$)");
  for(auto &p : paths) {
    std::string base = p.substr(p.rfind('/') + 1);
    std::smatch m;
    if(!std::regex_search(base, m, re)) continue;
    CsvDicts rows = dict_rows(read_maybe_gz(p));
    if(rows.empty()) continue;
    std::string day, st = m[1].str();
    if(model == "cip") { auto it = rows[0].find("Trading_Day"); day = it == rows[0].end() ? "" : it->second.substr(0, 10); }
    else day = st.substr(0, 4) + "-" + st.substr(4, 2) + "-" + st.substr(6, 2);
    if(!day.empty() && !out.count(day)) out[day] = ArchivedList{m[1].str(), rows};
  }
  return out;
}

typedef std::vector<std::pair<int64_t, double>> Bars;   // (start UTC seconds, close)

inline int64_t stamp_et(const std::string &stamp) {     // YYYYMMDD_HHMMSS (US Eastern) -> UTC
  return clock::et_to_utc(std::stoi(stamp.substr(0, 4)), (unsigned)std::stoi(stamp.substr(4, 2)), (unsigned)std::stoi(stamp.substr(6, 2)),
                          std::stoi(stamp.substr(9, 2)), std::stoi(stamp.substr(11, 2)), std::stoi(stamp.substr(13, 2)));
}
inline int64_t date_days(const std::string &d) {        // YYYY-MM-DD -> days since 1970-01-01
  return clock::days_from_civil(std::stoi(d.substr(0, 4)), (unsigned)std::stoi(d.substr(5, 2)), (unsigned)std::stoi(d.substr(8, 2)));
}

struct Sample {
  std::string day, product, stamp, regime;
  double price = 0, sigma = 0, hours_to_flat = 0;
  bool has[NH] = {false, false, false, false};
  double z[NH] = {0, 0, 0, 0}, ret[NH] = {0, 0, 0, 0};
};

// One sample from a pick and its hourly bars; false without enough bars
inline bool sample(const std::map<std::string, std::string> &row, const std::string &stamp, const Bars &bars,
                   const double *btc_change, Sample &s) {
  int64_t o = stamp_et(stamp);
  Bars past;
  for(auto &b : bars) if(b.first + 3600 <= o) past.push_back(b);
  if(past.size() < 4) return false;
  double price = past.back().second;
  if(!(price > 0)) return false;                 // a bad origin bar (zero close): no sample
  std::vector<double> closes;
  for(auto &b : past) closes.push_back(b.second);
  if(closes.size() > (size_t)RV_BARS + 1) closes.erase(closes.begin(), closes.end() - (RV_BARS + 1));
  double sig = sigma(closes);
  std::string day = row.at("Trading_Day").substr(0, 10);
  int64_t flat = clock::flatten_at(date_days(day));
  double hours_to_flat = (double)(flat - o) / 3600;
  bool any = false;
  for(int h = 0; h < NH; h++) {
    double hh = horizon_hours(h, hours_to_flat);
    double end = h == 3 ? (double)flat : (double)o + hh * 3600;
    const std::pair<int64_t, double> *last = nullptr;
    for(auto &b : bars) if((double)(b.first + 3600) <= end && b.first + 3600 > past.back().first + 3600) last = &b;
    if(!last || (h != 3 && (double)(last->first + 3600) < end - 1800)) continue;
    if(!(last->second > 0)) continue;            // a bad outcome bar: this horizon is left out
    double r = std::log(last->second / price);
    s.ret[h] = r;
    s.z[h] = r / (sig * std::sqrt(hh));
    s.has[h] = true;
    any = true;
  }
  if(!any) return false;
  s.day = day; s.product = row.at("Product"); s.stamp = stamp; s.price = price; s.sigma = sig;
  s.hours_to_flat = hours_to_flat; s.regime = regime(btc_change);
  return true;
}

// One TAM / FAM sample from a pick and its DAILY bars (a bar ends bar_hours after its start): the origin price is the
// close of the last bar ended by the list's run time; each horizon's label the close of the last bar ended by
// origin + horizon, which must end within one bar before it
inline bool sample_hold(const std::map<std::string, std::string> &row, const std::string &stamp, const Bars &bars,
                        const double *btc_change, const ModelCfg &mc, Sample &s) {
  double bar = mc.bar_hours * 3600;
  double o = (double)stamp_et(stamp);
  Bars past;
  for(auto &b : bars) if((double)b.first + bar <= o) past.push_back(b);
  if(past.size() < 4) return false;
  double price = past.back().second;
  if(!(price > 0)) return false;
  std::vector<double> closes;
  for(auto &b : past) closes.push_back(b.second);
  if(closes.size() > (size_t)mc.rv_bars + 1) closes.erase(closes.begin(), closes.end() - (mc.rv_bars + 1));
  double sig = sigma(closes, mc.rv_bars);
  bool any = false;
  for(size_t h = 0; h < mc.n(); h++) {
    double hh = mc.hours[h], end = o + hh * 3600;
    const std::pair<int64_t, double> *last = nullptr;
    for(auto &b : bars) if((double)b.first + bar <= end && b.first > past.back().first) last = &b;
    if(!last || (double)last->first + bar <= end - bar) continue;
    if(!(last->second > 0)) continue;
    double r = std::log(last->second / price);
    s.ret[h] = r;
    s.z[h] = r / (sig * std::sqrt(hh / mc.bar_hours));
    s.has[h] = true;
    any = true;
  }
  if(!any) return false;
  s.day = stamp.substr(0, 4) + "-" + stamp.substr(4, 2) + "-" + stamp.substr(6, 2);
  s.product = row.at("Product"); s.stamp = stamp; s.price = price; s.sigma = sig; s.hours_to_flat = 0.0; s.regime = regime(btc_change);
  return true;
}

inline double median(std::vector<double> v) {   // statistics.median
  std::sort(v.begin(), v.end());
  size_t n = v.size();
  if(n % 2 == 1) return v[n / 2];
  return (v[n / 2 - 1] + v[n / 2]) / 2;
}

// The factor that puts 50% (inner) / 80% (outer) of |z| inside the normal band
inline double band_scale(const std::vector<double> &zs, bool inner) {
  if(zs.empty()) return 1.0;
  double target = inner ? 0.6744897501960817 : 1.2815515655446004;
  std::vector<double> a;
  for(double v : zs) a.push_back(std::fabs(v));
  std::sort(a.begin(), a.end());
  size_t k = (size_t)((double)zs.size() * (inner ? 0.5 : 0.8));
  double q = a[std::min(zs.size() - 1, k)];
  if(!(q > 0)) return 1.0;
  double r = q / target;
  double m = CAL_MAX < r ? CAL_MAX : r;      // min(CAL_MAX, r)
  return CAL_MIN >= m ? CAL_MIN : m;         // max(CAL_MIN, m)
}

// The fitted model as forecast_model.json's object (keys in Python's insertion order; dumps sorts them)
inline Obj fit(const std::vector<Sample> &samples, const std::string &fit_date = "", const ModelCfg &mc = model_cfg("cip")) {
  Obj heads = Obj::new_dict();
  for(int h = 0; h < (int)mc.n(); h++) {
    std::vector<double> zs;
    for(auto &s : samples) if(s.has[h]) zs.push_back(s.z[h]);
    size_t n = zs.size();
    if(!n) continue;
    double w = (double)n / ((double)n + SHRINK_BAND);
    double inner = 1 + w * (band_scale(zs, true) - 1), outer = 1 + w * (band_scale(zs, false) - 1);
    Obj lean = Obj::new_dict();
    for(auto reg : REGIMES) {
      std::vector<double> rz;
      for(auto &s : samples) if(s.has[h] && s.regime == reg) rz.push_back(s.z[h]);
      if(!rz.empty()) lean.set(reg, Obj::number(py::round((double)rz.size() / ((double)rz.size() + SHRINK_LEAN) * median(rz), 5)));
    }
    Obj hd = Obj::new_dict();
    hd.set("n", Obj::integer((long long)n)); hd.set("inner", Obj::number(py::round(inner, 4)));
    hd.set("outer", Obj::number(py::round(outer, 4))); hd.set("lean", lean);
    heads.set(mc.horizons[(size_t)h], hd);
  }
  Obj m = Obj::new_dict();
  m.set("format", Obj::integer(MODEL_FORMAT)); m.set("fit_date", Obj::str(fit_date));
  m.set("samples", Obj::integer((long long)samples.size())); m.set("heads", heads);
  if(mc.name != "cip") m.set("model", Obj::str(mc.name));   // (CIP's file keeps its bytes)
  return m;
}

inline double interval_score(double y, double lo, double hi, double alpha = 0.2) {
  double a = lo - y, b = y - hi;
  return (hi - lo) + (2 / alpha) * (a > 0.0 ? a : 0.0) + (2 / alpha) * (b > 0.0 ? b : 0.0);
}

inline Obj backtest(const std::vector<Sample> &samples, int min_train_days = 5, const ModelCfg &mc = model_cfg("cip")) {
  const int NH = (int)mc.n();
  double bh = mc.bar_hours;
  std::vector<std::string> days;
  for(auto &s : samples) days.push_back(s.day);
  std::sort(days.begin(), days.end());
  days.erase(std::unique(days.begin(), days.end()), days.end());
  std::vector<std::vector<double>> model_s(NH), base_s(NH), c80(NH), c50(NH);
  for(size_t i = 0; i < days.size(); i++) {
    if((int)i < min_train_days) continue;
    const std::string &day = days[i];
    std::vector<Sample> train;
    for(auto &s : samples) if(s.day < day) train.push_back(s);
    Model model = model_from(fit(train, "", mc), mc);
    for(auto &s : samples) {
      if(s.day != day) continue;
      for(int h = 0; h < NH; h++) {
        if(!s.has[h]) continue;
        double r = s.ret[h], hh = horizon_hours(mc, h, s.hours_to_flat);
        std::vector<double> q = evaluate(model, s.sigma, h, hh, s.regime, bh), b = baseline(s.sigma, hh / bh);
        model_s[h].push_back(interval_score(r, q[0], q[4]));
        base_s[h].push_back(interval_score(r, b[0], b[4]));
        c80[h].push_back(q[0] <= r && r <= q[4] ? 1.0 : 0.0);
        c50[h].push_back(q[1] <= r && r <= q[3] ? 1.0 : 0.0);
      }
    }
  }
  auto total = [](const std::vector<double> &v) { py::Sum s; for(double x : v) s.add(x); return s.value(); };
  Obj out = Obj::new_dict();
  for(int h = 0; h < NH; h++) {
    size_t n = model_s[h].size();
    Obj o = Obj::new_dict();
    o.set("n", Obj::integer((long long)n));
    if(n) {
      double m = total(model_s[h]) / (double)n, b = total(base_s[h]) / (double)n;
      o.set("interval_model", Obj::number(m)); o.set("interval_base", Obj::number(b));
      o.set("skill", b != 0 ? Obj::number(1 - m / b) : Obj::none());
      o.set("coverage_80", Obj::number(total(c80[h]) / (double)n)); o.set("coverage_50", Obj::number(total(c50[h]) / (double)n));
    }
    out.set(mc.horizons[(size_t)h], o);
  }
  return out;
}

// The fit, with each horizon's head kept only where the backtest shows it beats the baseline
inline Obj fit_selected(const std::vector<Sample> &samples, const std::string &fit_date = "", const ModelCfg &mc = model_cfg("cip")) {
  Obj model = fit(samples, fit_date, mc);
  Obj bt = backtest(samples, 5, mc);
  model.set("backtest", bt);
  Obj &heads = *model.getp("heads");
  for(auto &kv : heads.dict) {
    const Obj *b = bt.get(kv.first);
    long long n = b && b->get("n") ? b->get("n")->i : 0;
    const Obj *sk = b ? b->get("skill") : nullptr;
    double skill = sk && !sk->is_none() ? sk->f : 0;
    if(n < SELECT_MIN_N || skill <= 0) {
      std::string st = !sk || sk->is_none() ? "None" : py::repr(py::round(sk->f, 4));
      kv.second.set("dropped", Obj::str("not better than the volatility cone out of sample (n " + std::to_string(n) + ", skill " + st + ")"));
      kv.second.set("inner", Obj::number(1.0)); kv.second.set("outer", Obj::number(1.0)); kv.second.set("lean", Obj::new_dict());
    }
  }
  return model;
}

inline Obj sorted_keys(const Obj &o) {   // json.dumps(sort_keys=True)
  Obj r = o;
  if(r.kind == Obj::DICT) {
    for(auto &kv : r.dict) kv.second = sorted_keys(kv.second);
    std::stable_sort(r.dict.begin(), r.dict.end(), [](const std::pair<std::string, Obj> &a, const std::pair<std::string, Obj> &b) { return a.first < b.first; });
  } else if(r.kind == Obj::LIST) {
    for(auto &x : r.list) x = sorted_keys(x);
  }
  return r;
}

inline std::vector<double> to_prices(double price, const std::vector<double> &logq) {
  std::vector<double> out(5);
  for(int i = 0; i < 5; i++) out[i] = price * std::exp(logq[i]);
  return out;
}

}  // namespace cone
}  // namespace oca

#endif  // __OCA_CONE_CONE_H__
