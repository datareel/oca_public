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
// regime.h: the crypto market regime shared by every OCA model (oca_public python/oca_market/regime.py's twin, byte for
// byte in its files). BTC's drawdown from its rolling high_days (365) daily-close high:
//
//     bull        drawdown under correction_drawdown_pct (20)
//     correction  correction_drawdown_pct to bear_drawdown_pct (20-35)
//     bear        bear_drawdown_pct (35) or more; once bear, it stays bear until BTC closes over a rising SMA 200
//                 (the one-year high ages out in a long bear market: v2, personal 11/23)
//     winter      a crypto winter (owner 11/23): BTC under a falling SMA 200 (lower than 30 days before) and either
//                 winter_drawdown_pct (50) or more under the cycle high (the highest close of cycle_days, 1460) or
//                 bear for winter_bear_days (60) days in a row
//     information BTC SMA 50 / 200 cross, 24 h and 7 d change, Fear & Greed, BTC dominance, BTC perp funding
//
// Config $OCA_DATA/etc/oca_regime.json (a key left out keeps its default; a bad value or file = the defaults):
// correction_drawdown_pct, bear_drawdown_pct, high_days, override auto|bull|correction|bear|winter, cip_mode /
// trader_mode record|off, winter_drawdown_pct, winter_bear_days, cycle_days, next_halving (YYYY-MM-DD). Output $OCAvar/oca_market/regime.json (sorted keys, indent 1) and regime_history.jsonl (a line when the
// state or the day changes). Fear & Greed and dominance at most once an hour (carried over from the last file).
// Patterns, not predictions: the regime describes where BTC is, never where it goes. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_MARKET_REGIME_H__
#define __OCA_MARKET_REGIME_H__

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "py_fmt.h"
#include "py_json.h"
#include "pyobj.h"

namespace oca {
namespace regime {

using py::Obj;

struct RegimeError : std::runtime_error { explicit RegimeError(const std::string &m) : std::runtime_error(m) {} };

struct Config {
  double correction = 20.0, bear = 35.0;
  long long high_days = 365;
  std::string override_ = "auto", cip_mode = "record", trader_mode = "record";
  double winter = 50.0;
  long long winter_bear_days = 60, cycle_days = 1460;
  std::string next_halving = "2028-04-15";
  Obj to_obj() const {      // sorted keys (json.dump sort_keys)
    Obj o = Obj::new_dict();
    o.set("bear_drawdown_pct", Obj::number(bear)); o.set("cip_mode", Obj::str(cip_mode)); o.set("correction_drawdown_pct", Obj::number(correction));
    o.set("cycle_days", Obj::integer(cycle_days)); o.set("high_days", Obj::integer(high_days)); o.set("next_halving", Obj::str(next_halving));
    o.set("override", Obj::str(override_)); o.set("trader_mode", Obj::str(trader_mode));
    o.set("winter_bear_days", Obj::integer(winter_bear_days)); o.set("winter_drawdown_pct", Obj::number(winter));
    return o;
  }
};

static const size_t SLOPE_DAYS = 30;      // the SMA 200 is falling when it is under its value 30 days before

// "YYYY-MM-DD" -> days since 1970-01-01; false unless exactly that form and a real date
inline bool iso_day(const std::string &v, int64_t &out) {
  if(v.size() != 10 || v[4] != '-' || v[7] != '-') return false;
  for(size_t i : {0, 1, 2, 3, 5, 6, 8, 9}) if(v[i] < '0' || v[i] > '9') return false;
  int y = std::stoi(v.substr(0, 4)), m = std::stoi(v.substr(5, 2)), d = std::stoi(v.substr(8, 2));
  static const int md[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
  if(y < 1 || m < 1 || m > 12 || d < 1 || d > md[m - 1] + (m == 2 && leap ? 1 : 0)) return false;
  out = clock::days_from_civil(y, (unsigned)m, (unsigned)d);
  return true;
}

// load_config(doc): throws RegimeError on a bad value (read_config turns that into the defaults)
inline Config load_config(const Obj &doc) {
  Config c;
  if(doc.kind != Obj::DICT) throw RegimeError("the regime config is not a JSON object");
  for(const char *k : {"correction_drawdown_pct", "bear_drawdown_pct"}) {
    const Obj *v = doc.get(k);
    if(!v) continue;
    if(!(v->kind == Obj::INT || v->kind == Obj::FLOAT) || !(v->num() > 0 && v->num() < 100))
      throw RegimeError(std::string(k) + " must be a number between 0 and 100");
    (std::string(k) == "correction_drawdown_pct" ? c.correction : c.bear) = v->num();
  }
  if(c.correction > c.bear) throw RegimeError("correction_drawdown_pct must not be over bear_drawdown_pct");
  if(const Obj *v = doc.get("high_days")) {
    if(v->kind != Obj::INT || v->i < 30 || v->i > 3650) throw RegimeError("high_days must be a whole number 30-3650");
    c.high_days = v->i;
  }
  if(const Obj *v = doc.get("winter_drawdown_pct")) {
    if(!(v->kind == Obj::INT || v->kind == Obj::FLOAT) || !(v->num() > 0 && v->num() < 100))
      throw RegimeError("winter_drawdown_pct must be a number between 0 and 100");
    c.winter = v->num();
  }
  if(const Obj *v = doc.get("winter_bear_days")) {
    if(v->kind != Obj::INT || v->i < 1 || v->i > 3650) throw RegimeError("winter_bear_days must be a whole number 1-3650");
    c.winter_bear_days = v->i;
  }
  if(const Obj *v = doc.get("cycle_days")) {
    if(v->kind != Obj::INT || v->i < 365 || v->i > 3650) throw RegimeError("cycle_days must be a whole number 365-3650");
    c.cycle_days = v->i;
  }
  if(const Obj *v = doc.get("next_halving")) {
    int64_t dn;
    if(v->kind != Obj::STR || !iso_day(v->s, dn)) throw RegimeError("next_halving must be a date YYYY-MM-DD");
    c.next_halving = v->s;
  }
  if(const Obj *v = doc.get("override")) {
    std::string s = v->kind == Obj::STR ? v->s : "";
    if(v->kind != Obj::STR || !(s == "auto" || s == "bull" || s == "correction" || s == "bear" || s == "winter"))
      throw RegimeError("override must be one of auto, bull, correction, bear, winter");
    c.override_ = s;
  }
  for(const char *k : {"cip_mode", "trader_mode"}) {
    const Obj *v = doc.get(k);
    if(!v) continue;
    if(v->kind != Obj::STR || !(v->s == "record" || v->s == "off")) throw RegimeError(std::string(k) + " must be one of record, off");
    (std::string(k) == "cip_mode" ? c.cip_mode : c.trader_mode) = v->s;
  }
  return c;
}

inline std::string read_text(const std::string &p) { std::ifstream in(p, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }

inline Config read_config(const std::string &etc_dir) {
  std::string p = etc_dir + "/oca_regime.json";
  if(!std::filesystem::exists(p)) return Config();
  try { return load_config(py::loads(read_text(p))); } catch(...) { return Config(); }
}

inline std::string state_of(double dd, const Config &c) { return dd >= c.bear ? "bear" : dd >= c.correction ? "correction" : "bull"; }

struct Bar { std::string d; double c; };

// compute(bars, cfg): the regime fields (no slow values, funding, stamps)
inline Obj compute(std::vector<Bar> bars, const Config &cfg) {
  std::vector<Bar> b;
  for(auto &x : bars) if(!x.d.empty() && x.c > 0) b.push_back(x);
  std::stable_sort(b.begin(), b.end(), [](const Bar &x, const Bar &y) { return x.d < y.d; });
  if(b.empty()) throw RegimeError("no bars");
  size_t n = (size_t)cfg.high_days, cn = (size_t)cfg.cycle_days, len = b.size();
  std::vector<double> closes;
  for(auto &x : b) closes.push_back(x.c);
  std::vector<double> s200s(len, 0.0);       // SMA 200 of each day (0 = none before day 200)
  std::vector<bool> h200s(len, false);
  for(size_t i = 199; i < len; i++) {
    py::Sum s;
    for(size_t k = i - 199; k <= i; k++) s.add(closes[k]);
    s200s[i] = s.value() / 200.0; h200s[i] = true;
  }
  std::vector<std::string> states;
  long long bear_run = 0;
  for(size_t i = 0; i < len; i++) {
    size_t lo = i + 1 >= n ? i + 1 - n : 0;
    double hi = *std::max_element(closes.begin() + lo, closes.begin() + i + 1);
    std::string st = state_of((1 - closes[i] / hi) * 100, cfg);
    bool hp = i >= SLOPE_DAYS && h200s[i] && h200s[i - SLOPE_DAYS];
    bool falling = hp && s200s[i] < s200s[i - SLOPE_DAYS];
    bool under_falling = falling && closes[i] < s200s[i];
    if(st != "bear" && !states.empty() && (states.back() == "bear" || states.back() == "winter")) {
      bool rising = hp && s200s[i] > s200s[i - SLOPE_DAYS];
      if(!(rising && closes[i] > s200s[i])) st = "bear";      // sticky: out of a bear market only over a rising SMA 200
    }
    bear_run = st == "bear" ? bear_run + 1 : 0;
    size_t clo = i + 1 >= cn ? i + 1 - cn : 0;
    double chi = *std::max_element(closes.begin() + clo, closes.begin() + i + 1);
    double cyc = (1 - closes[i] / chi) * 100;
    if(under_falling && (st == "bear" || st == "correction") && (cyc >= cfg.winter || bear_run >= cfg.winter_bear_days)) st = "winter";
    states.push_back(st);
  }
  size_t wlo = len > n ? len - n : 0;
  auto it = std::max_element(closes.begin() + wlo, closes.end());     // the first of the highest (list.index)
  double hi = *it;
  size_t hi_i = (size_t)(it - closes.begin());
  double dd = (1 - closes.back() / hi) * 100;
  std::string computed = states.back(), since = b.back().d;
  for(size_t i = len; i-- > 0;) { if(states[i] != computed) break; since = b[i].d; }
  auto sma = [&](size_t k, bool &have) {
    have = len >= k;
    if(!have) return 0.0;
    py::Sum s;
    for(size_t i = len - k; i < len; i++) s.add(closes[i]);
    return s.value() / (double)k;
  };
  bool h50, h200;
  double s50 = sma(50, h50), s200 = sma(200, h200);
  size_t cwlo = len > cn ? len - cn : 0;
  auto cit = std::max_element(closes.begin() + cwlo, closes.end());
  double chi = *cit;
  size_t chi_i = (size_t)(cit - closes.begin());
  bool have_slope = len > SLOPE_DAYS && h200s[len - 1] && h200s[len - 1 - SLOPE_DAYS];
  int64_t last_dn = 0, halving_dn = 0;
  iso_day(b.back().d.substr(0, 10), last_dn);
  iso_day(cfg.next_halving, halving_dn);
  std::string state = cfg.override_ == "auto" ? computed : cfg.override_;
  Obj r = Obj::new_dict();
  r.set("state", Obj::str(state)); r.set("computed_state", Obj::str(computed)); r.set("override", Obj::str(cfg.override_));
  r.set("drawdown_pct", Obj::number(py::round(dd, 4))); r.set("high_close", Obj::number(hi)); r.set("high_date", Obj::str(b[hi_i].d));
  r.set("last_close", Obj::number(closes.back())); r.set("last_date", Obj::str(b.back().d));
  r.set("sma50", h50 ? Obj::number(s50) : Obj::none()); r.set("sma200", h200 ? Obj::number(s200) : Obj::none());
  r.set("cross", !h50 || !h200 ? Obj::none() : Obj::str(s50 > s200 ? "golden" : "death"));
  r.set("btc_change_24h", len >= 2 ? Obj::number(closes[len - 1] / closes[len - 2] - 1) : Obj::none());
  r.set("btc_change_7d", len >= 8 ? Obj::number(closes[len - 1] / closes[len - 8] - 1) : Obj::none());
  r.set("since", Obj::str(since)); r.set("high_days", Obj::integer(cfg.high_days));
  Obj th = Obj::new_list();
  th.push(Obj::number(cfg.correction)); th.push(Obj::number(cfg.bear));
  r.set("thresholds", th);
  r.set("cycle_high_close", Obj::number(chi)); r.set("cycle_high_date", Obj::str(b[chi_i].d));
  r.set("cycle_drawdown_pct", Obj::number(py::round((1 - closes.back() / chi) * 100, 4)));
  r.set("sma200_change_30d", have_slope ? Obj::number(s200s[len - 1] / s200s[len - 1 - SLOPE_DAYS] - 1) : Obj::none());
  r.set("next_halving", Obj::str(cfg.next_halving));
  r.set("days_to_halving", Obj::integer(halving_dn - last_dn));
  r.set("winter_drawdown_pct", Obj::number(cfg.winter));
  return r;
}

inline std::string fmt(const char *f, double v) { char b[64]; snprintf(b, sizeof(b), f, v); return b; }

inline std::string narrative(const Obj &r) {
  std::string state = r.get("state")->s;
  std::string words = state == "bull" ? "a bull market" : state == "correction" ? "a correction" : state == "winter" ? "a crypto winter" : "a bear market";
  const Obj *hd = r.get("high_days");
  std::string out = "BTC is " + py::f(r.get("drawdown_pct")->num(), 1) + "% under its " + std::to_string(hd ? hd->i : 365) + " day high (" +
                    r.get("high_close")->pystr() + ", " + r.get("high_date")->s + "): " + words + " since " + r.get("since")->s;
  const Obj *ov = r.get("override");
  if(ov && !ov->is_none() && ov->s != "auto") out += " (set by hand; computed: " + r.get("computed_state")->s + ")";
  std::vector<std::string> extra;
  const Obj *cd = r.get("cycle_drawdown_pct");
  if(cd && !cd->is_none())
    extra.push_back(py::f(cd->num(), 1) + "% under the cycle high (" + r.get("cycle_high_close")->pystr() + ", " + r.get("cycle_high_date")->s + ")");
  const Obj *dh = r.get("days_to_halving");
  if(dh && !dh->is_none()) extra.push_back(std::to_string(dh->i) + " days to the halving (" + r.get("next_halving")->s + ")");
  const Obj *cr = r.get("cross");
  if(cr && cr->truthy()) extra.push_back(std::string("SMA 50 ") + (cr->s == "golden" ? "over" : "under") + " SMA 200");
  const Obj *fg = r.get("fear_greed");
  if(fg && !fg->is_none()) {
    const Obj *fl = r.get("fear_greed_label");
    extra.push_back("Fear & Greed " + fg->pystr() + " (" + (fl ? fl->pystr() : "") + ")");
  }
  const Obj *dom = r.get("btc_dominance_pct");
  if(dom && !dom->is_none()) extra.push_back("BTC dominance " + py::f(dom->num(), 1) + "%");
  const Obj *fr = r.get("btc_funding_rate");
  if(fr && !fr->is_none()) extra.push_back("BTC perp funding " + py::f(100 * fr->num(), 4, true) + "%/h");
  std::string ex;
  for(size_t i = 0; i < extra.size(); i++) ex += (i ? ", " : "") + extra[i];
  return out + (extra.empty() ? "" : "; " + ex) + ".";
}

inline Obj sorted(const Obj &o) {
  if(o.kind == Obj::DICT) {
    Obj out = Obj::new_dict();
    std::vector<std::pair<std::string, Obj>> v = o.dict;
    std::sort(v.begin(), v.end(), [](const std::pair<std::string, Obj> &a, const std::pair<std::string, Obj> &b) { return a.first < b.first; });
    for(auto &kv : v) out.set(kv.first, sorted(kv.second));
    return out;
  }
  if(o.kind == Obj::LIST) { Obj out = Obj::new_list(); for(auto &x : o.list) out.push(sorted(x)); return out; }
  return o;
}

inline Obj read(const std::string &folder) {
  try {
    std::string t = read_text(folder + "/regime.json");
    if(t.empty()) return Obj::none();
    return py::loads(t);
  } catch(...) { return Obj::none(); }
}

// refresh: compute and write. slow() -> {fear_greed, fear_greed_label, btc_dominance_pct}; funding: the BTC perpetual's
// funding rate or None. now_ts: the instant (seconds, may carry a fraction like datetime.timestamp()).
inline Obj refresh(const std::vector<Bar> &bars, const std::string &etc_dir, const std::string &folder, double now_ts,
                   const std::function<Obj()> &slow, const Obj &funding) {
  Config cfg = read_config(etc_dir);
  Obj r = compute(bars, cfg);
  Obj last = read(folder);
  const Obj *sa = last.kind == Obj::DICT ? last.get("slow_at") : nullptr;
  bool fresh = sa && sa->truthy() && now_ts - sa->num() < 3600;
  Obj sl;
  if(fresh) {
    sl = Obj::new_dict();
    for(const char *k : {"fear_greed", "fear_greed_label", "btc_dominance_pct"}) sl.set(k, last.get(k) ? *last.get(k) : Obj::none());
    r.set("slow_at", *sa);
  } else {
    sl = slow();
    r.set("slow_at", Obj::number(now_ts));
  }
  for(auto &kv : sl.dict) r.set(kv.first, kv.second);
  r.set("btc_funding_rate", funding);
  r.set("computed_at", Obj::str(clock::stamp((int64_t)std::floor(now_ts))));
  r.set("config", cfg.to_obj());
  r.set("narrative", Obj::str(narrative(r)));
  std::filesystem::create_directories(folder);
  std::string tmp = folder + "/.regime.json.tmp";
  { std::ofstream f(tmp, std::ios::binary); f << sorted(r).dumps(1); }
  std::filesystem::rename(tmp, folder + "/regime.json");
  bool changed = last.kind != Obj::DICT || last.dict.empty() || !last.get("state") || *last.get("state") != *r.get("state") ||
                 !last.get("last_date") || *last.get("last_date") != *r.get("last_date");
  if(changed) {
    Obj h = Obj::new_dict();
    for(const char *k : {"computed_at", "state", "computed_state", "drawdown_pct", "last_date", "last_close", "fear_greed", "btc_dominance_pct",
                         "btc_funding_rate"})
      h.set(k, r.get(k) ? *r.get(k) : Obj::none());
    std::ofstream f(folder + "/regime_history.jsonl", std::ios::app);
    f << h.dumps() << "\n";
  }
  return r;
}

}  // namespace regime
}  // namespace oca

#endif  // __OCA_MARKET_REGIME_H__
