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
// loss_review.h: the daily loss review of both books (oca_public python/oca_trader/loss_review.py's twin, byte for
// byte in its files): every losing round trip of the long trader (trading/coinbase/<mode>/<day>.jsonl) and of the
// futures shorts (trading/coinbase/virtual_futures/<day>.jsonl), one record each: the fills, the plan and exit plan,
// the P&L, the 5 minute technicals at the entry and the exit (day VWAP, EMA9 / EMA20 / SMA50, MACD, RSI14, Parabolic
// SAR, relative volume, % from the day's high / low / open), the candle shapes, the hourly setups (oca_patterns) of the
// 6 hours before, BTC's move, the market regime, the weekend flag, the coin's news (the enriched oca_news store),
// what the coin did after the exit, and the rule-based likely causes. Writes trading/coinbase/<book>/losses/<day>.jsonl
// (sorted keys; the last line of an id is its current version) and <day>.md. INTERNAL ONLY. A final loss (its
// after-exit window ended) is kept unless forced. Patterns, not predictions. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_LOSS_REVIEW_H__
#define __OCA_TRADER_LOSS_REVIEW_H__

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "ledger.h"
#include "news_store.h"
#include "oca_clock.h"
#include "patterns.h"
#include "pd.h"
#include "py_fmt.h"
#include "pyobj.h"
#include "records.h"
#include "trader_page.h"

namespace oca {
namespace loss {

using py::Obj;
using pd::Series;
using Frame = patterns::Frame;

static const int BAR_MIN = 5;
static const size_t MAX_NEWS = 30;
static const char *SHORTS_BOOK = "virtual_futures";
static const int64_t NONE_T = INT64_MIN;

// ---- small Python helpers ----
inline Obj val(const Obj *o) { return o ? *o : Obj::none(); }
inline bool tr(const Obj *o) { return o && o->truthy(); }
inline const Obj *orr(std::initializer_list<const Obj *> xs) {     // `a or b or c` (the last when none is truthy)
  const Obj *last = nullptr;
  for(auto x : xs) { if(tr(x)) return x; last = x; }
  return last;
}
// _r(x, n): None for None / not a number / NaN, else round(float(x), n)
inline Obj R(const Obj *x, int n = 6) {
  if(!x || x->is_none()) return Obj::none();
  double v;
  if(x->kind == Obj::STR) { char *e; v = strtod(x->s.c_str(), &e); if(*e || x->s.empty()) return Obj::none(); }
  else if(x->kind == Obj::INT || x->kind == Obj::FLOAT || x->kind == Obj::BOOL) v = x->num();
  else return Obj::none();
  if(std::isnan(v)) return Obj::none();
  return Obj::number(py::round(v, n));
}
inline Obj R(double v, int n = 6) { Obj o = Obj::number(v); return R(&o, n); }
inline std::string cut(const std::string &s, size_t chars) {      // s[:chars] by characters (UTF-8)
  size_t i = 0, k = 0;
  while(i < s.size() && k < chars) { unsigned char c = (unsigned char)s[i]; i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; k++; }
  return s.substr(0, std::min(i, s.size()));
}
inline std::string S(const Obj *o) { return o ? o->pystr() : "None"; }   // str(x) / '%s' % x

// _et(text): a ledger time (naive ET, or with an offset / Z) -> the instant; NONE_T for '' / None
inline int64_t et(const Obj *o) {
  if(!o || o->kind != Obj::STR || o->s.empty()) return NONE_T;
  const std::string &s = o->s;
  int y, mo, d, h = 0, mi = 0, se = 0;
  if(sscanf(s.c_str(), "%4d-%2d-%2d", &y, &mo, &d) != 3) return NONE_T;
  if(s.size() >= 19) sscanf(s.c_str() + 11, "%2d:%2d:%2d", &h, &mi, &se);
  size_t p = 19;
  if(p < s.size() && s[p] == '.') { p++; while(p < s.size() && isdigit((unsigned char)s[p])) p++; }
  if(s.size() <= 19 || p >= s.size()) {
    // naive ET: the fall-back hour reads as the first one (EDT), a spring-forward gap time moves forward to 03:00
    // EDT (pandas tz_localize ambiguous=True, nonexistent='shift_forward')
    int64_t t = clock::et_to_utc(y, (unsigned)mo, (unsigned)d, h, mi, se);
    clock::Local l = clock::to_et(t);
    if(l.hour != h || l.minute != mi) return clock::et_to_utc(y, (unsigned)mo, (unsigned)d, 3, 0, 0);
    return t;
  }
  int64_t local = clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + se;
  if(s[p] == 'Z') return local;
  int sign = s[p] == '-' ? -1 : 1, oh = 0, om = 0;
  sscanf(s.c_str() + p + 1, "%2d:%2d", &oh, &om);
  return local - sign * (oh * 3600 + om * 60);
}
inline std::string et_fmt(int64_t t, const char *what) {          // strftime of the ET wall time
  clock::Local l = clock::to_et(t);
  char b[32];
  if(std::string(what) == "HMS") snprintf(b, sizeof(b), "%02d:%02d:%02d", l.hour, l.minute, l.second);
  else if(std::string(what) == "HM") snprintf(b, sizeof(b), "%02d:%02d", l.hour, l.minute);
  else if(std::string(what) == "mdHM") snprintf(b, sizeof(b), "%02u-%02u %02d:%02d", l.month, l.day, l.hour, l.minute);
  else snprintf(b, sizeof(b), "%04d-%02u-%02u", l.year, l.month, l.day);
  return b;
}

// ---- frames ----
inline Frame slice(const Frame &f, const std::function<bool(int64_t)> &keep) {
  Frame o;
  for(size_t i = 0; i < f.size(); i++)
    if(keep(f.t[i])) {
      o.t.push_back(f.t[i]); o.open.push_back(f.open[i]); o.high.push_back(f.high[i]); o.low.push_back(f.low[i]);
      o.close.push_back(f.close[i]); o.volume.push_back(f.volume[i]);
    }
  return o;
}
inline Frame closed(const Frame &f, int64_t at) { return slice(f, [at](int64_t t) { return t + BAR_MIN * 60 <= at; }); }
inline Frame tail(const Frame &f, size_t n) {
  size_t from = f.size() > n ? f.size() - n : 0;
  Frame o;
  for(size_t i = from; i < f.size(); i++) {
    o.t.push_back(f.t[i]); o.open.push_back(f.open[i]); o.high.push_back(f.high[i]); o.low.push_back(f.low[i]);
    o.close.push_back(f.close[i]); o.volume.push_back(f.volume[i]);
  }
  return o;
}

inline Series ema(const Series &s, int n) { return pd::ewm_mean(s, pd::alpha_from_span(n)); }

inline Obj rsi(const Series &c, int n = 14) {
  if((int)c.size() <= n) return Obj::none();
  Series d = pd::diff(c), up(c.size()), dn(c.size());
  for(size_t i = 0; i < c.size(); i++) {
    up[i] = pd::isna(d[i]) ? d[i] : std::max(d[i], 0.0);
    dn[i] = pd::isna(d[i]) ? d[i] : -std::min(d[i], 0.0);
  }
  double a = pd::alpha_from_alpha(1.0 / n);
  double u = pd::ewm_mean(up, a).back(), w = pd::ewm_mean(dn, a).back();
  if(w == 0) return Obj::number(100.0);         // `not dn` (NaN is truthy)
  return Obj::number(py::round(100 - 100 / (1 + u / w), 1));
}

// _psar: (sar rounded to 6, 'up' | 'down') of the last bar; None, None with fewer than 3 bars
inline std::pair<Obj, Obj> psar(const Frame &b, double af0 = 0.02, double step = 0.02, double amax = 0.2) {
  size_t n = b.size();
  if(n < 3) return {Obj::none(), Obj::none()};
  const auto &hi = b.high, &lo = b.low;
  bool up = true;
  double af = af0, ep = hi[0], sar = lo[0];
  for(size_t i = 1; i < n; i++) {
    sar = sar + af * (ep - sar);
    if(up) {
      sar = std::min(sar, std::min(lo[i - 1], i > 1 ? lo[i - 2] : lo[i - 1]));
      if(lo[i] < sar) { up = false; sar = ep; ep = lo[i]; af = af0; }
      else if(hi[i] > ep) { ep = hi[i]; af = std::min(amax, af + step); }
    } else {
      sar = std::max(sar, std::max(hi[i - 1], i > 1 ? hi[i - 2] : hi[i - 1]));
      if(hi[i] > sar) { up = true; sar = ep; ep = hi[i]; af = af0; }
      else if(lo[i] < ep) { ep = lo[i]; af = std::min(amax, af + step); }
    }
  }
  return {R(sar), Obj::str(up ? "up" : "down")};
}

inline Obj technicals(const Frame &df, int64_t at, double price, const std::string &day) {
  Obj out = Obj::new_dict();
  if(!df.size() || at == NONE_T) return out;
  Frame cl = closed(df, at);
  if(!cl.size()) return out;
  Frame today = slice(cl, [&](int64_t t) { return et_fmt(t, "D") == day; });
  out.set("price", R(price));
  if(today.size()) {
    size_t n = today.size();
    Series tp(n), tv(n);
    for(size_t i = 0; i < n; i++) { tp[i] = (today.high[i] + today.low[i] + today.close[i]) / 3; tv[i] = tp[i] * today.volume[i]; }
    double vs = pd::np_sum(today.volume);
    out.set("vwap", vs > 0 ? R(pd::np_sum(tv) / vs) : Obj::none());
    double hod = pd::max(today.high), lod = pd::min(today.low), op = today.open[0];
    out.set("pct_from_hod", hod ? R((price / hod - 1) * 100, 2) : Obj::none());
    out.set("pct_from_lod", lod ? R((price / lod - 1) * 100, 2) : Obj::none());
    out.set("pct_from_day_open", op ? R((price / op - 1) * 100, 2) : Obj::none());
  }
  const Series &c = cl.close;
  size_t n = c.size();
  if(n >= 9) out.set("ema9_5m", R(ema(c, 9).back()));
  if(n >= 20) out.set("ema20_5m", R(ema(c, 20).back()));
  if(n >= 50) out.set("sma50_5m", R(pd::mean(c, n - 50, n)));
  if(n >= 30) {
    Series e12 = ema(c, 12), e26 = ema(c, 26), macd(n), hist(n);
    for(size_t i = 0; i < n; i++) macd[i] = e12[i] - e26[i];
    Series sig = ema(macd, 9);
    for(size_t i = 0; i < n; i++) hist[i] = macd[i] - sig[i];
    out.set("macd_5m", R(macd.back(), 8)); out.set("macd_signal_5m", R(sig.back(), 8)); out.set("macd_hist_5m", R(hist.back(), 8));
    out.set("macd_hist_slope3_5m", n >= 4 ? R((hist[n - 1] - hist[n - 4]) / 3, 9) : Obj::none());
  }
  out.set("rsi14_5m", rsi(c));
  auto ps = psar(tail(cl, 120));
  out.set("psar_5m", ps.first); out.set("psar_trend_5m", ps.second);
  if(cl.size() >= 21) {
    const Series &v = cl.volume;
    size_t m = v.size();
    double avg = pd::mean(v, m - 21, m - 1);
    out.set("rel_volume_5m", avg ? R(v[m - 1] / avg, 2) : Obj::none());
  }
  return out;
}

inline Obj shape(const char *name, const char *dir) { Obj o = Obj::new_dict(); o.set("name", Obj::str(name)); o.set("direction", Obj::str(dir)); return o; }

inline Obj candles_at(const Frame &df, int64_t at) {
  Obj out = Obj::new_list();
  if(!df.size() || at == NONE_T) return out;
  Frame b = tail(closed(df, at), 2);
  if(b.size() < 1) return out;
  size_t k = b.size() - 1;
  double o = b.open[k], h = b.high[k], l = b.low[k], c = b.close[k];
  double rng = h - l;
  if(rng <= 0) { out.push(shape("flat bar", "none")); return out; }
  double body = std::fabs(c - o), upper = h - std::max(o, c), lower = std::min(o, c) - l;
  if(body <= 0.1 * rng) out.push(shape("doji", "none"));
  if(lower >= 2 * body && upper <= body && body > 0) out.push(shape("hammer", "long"));
  if(upper >= 2 * body && lower <= body && body > 0) out.push(shape("shooting star", "short"));
  if(body >= 0.7 * rng) out.push(shape(c > o ? "big green body" : "big red body", c > o ? "long" : "short"));
  if(b.size() == 2) {
    double po = b.open[0], pc = b.close[0];
    bool covers = std::max(o, c) >= std::max(po, pc) && std::min(o, c) <= std::min(po, pc);
    if(pc < po && c > o && covers) out.push(shape("bullish engulfing", "long"));
    if(pc > po && c < o && covers) out.push(shape("bearish engulfing", "short"));
  }
  return out;
}

inline Obj setups_before(const Frame &hourly, int64_t at, int hours = 6) {
  Obj out = Obj::new_list();
  if(!hourly.size() || at == NONE_T) return out;
  Frame done = slice(hourly, [at](int64_t t) { return t + 3600 <= at; });
  for(auto &d : patterns::detect(done)) {
    int64_t t = records::parse_utc(d.time);
    if(at - hours * 3600 <= t && t <= at) {
      Obj x = Obj::new_dict();
      x.set("setup", Obj::str(d.setup)); x.set("time", Obj::str(et_fmt(t, "HM"))); x.set("note", Obj::str(d.note));
      out.push(x);
    }
  }
  return out;
}

inline Obj after_exit(const Frame &df, int64_t at, double price, const std::string &day, int64_t now) {
  Obj out = Obj::new_dict();
  if(!df.size() || !price || std::isnan(price) || at == NONE_T) { out.set("complete", Obj::boolean(false)); return out; }
  int y, m, d;
  sscanf(day.c_str(), "%4d-%2d-%2d", &y, &m, &d);
  int64_t end_day = clock::et_to_utc(y, (unsigned)m, (unsigned)d, 23, 55, 0);
  int64_t from = at - ((at % 300) + 300) % 300 + BAR_MIN * 60;
  const std::pair<const char *, int64_t> ends[3] = {{"30m", at + 1800}, {"60m", at + 3600}, {"day_end", end_day}};
  for(auto &e : ends) {
    Frame w = slice(df, [&](int64_t t) { return t >= from && t < e.second; });
    out.set(std::string("max_up_") + e.first + "_pct", w.size() ? R((pd::max(w.high) / price - 1) * 100, 2) : Obj::none());
    out.set(std::string("max_down_") + e.first + "_pct", w.size() ? R((pd::min(w.low) / price - 1) * 100, 2) : Obj::none());
  }
  out.set("complete", Obj::boolean(now >= std::max(end_day, at + 3600)));
  return out;
}

inline bool price_at(const Frame &df, int64_t at, double &out) {
  if(!df.size() || at == NONE_T) return false;
  Frame c = closed(df, at);
  if(!c.size()) return false;
  out = c.close.back();
  return true;
}

// ---- the trades ----
inline Obj fill_of(const Obj &intent, const Obj &r, double price, double qty, const std::string &cid) {
  Obj f = Obj::new_dict();
  f.set("side", val(intent.get("side"))); f.set("leg", val(intent.get("leg"))); f.set("purpose", val(intent.get("purpose")));
  f.set("price", R(price, 8)); f.set("qty", R(qty, 8)); f.set("time", Obj::str(S(r.get("time")))); f.set("client_order_id", Obj::str(cid));
  f.set("limit", val(intent.get("limit_price"))); f.set("stop", val(intent.get("stop_price")));
  return f;
}

inline std::vector<Obj> long_trips(const std::vector<Obj> &records, const std::string &day, const std::string &ledger_path) {
  Obj total;
  std::vector<Obj> trades = pages::trader_page::day_trades(day, ledger_path, nullptr, total);
  std::map<std::string, Obj> intents;
  std::map<std::string, double> last;
  std::vector<std::pair<std::string, std::vector<Obj>>> fills, events;
  std::map<std::string, Obj> levels, modes, stops, decided;
  auto list_of = [](std::vector<std::pair<std::string, std::vector<Obj>>> &v, const std::string &k) -> std::vector<Obj> & {
    for(auto &x : v) if(x.first == k) return x.second;
    v.push_back({k, {}});
    return v.back().second;
  };
  static const std::set<std::string> EV = {"rejected", "error", "cancel_requested", "replaced", "stop_moved", "kill", "flattened", "gate_flag"};
  for(auto &r : records) {
    std::string ev = r.get("event") ? r.get("event")->pystr() : "";
    const Obj *pp = r.get("product");
    std::string pid = tr(pp) ? pp->pystr() : (r.get("intent") && tr(r.get("intent")->get("product")) ? r.get("intent")->get("product")->pystr() : "");
    if(ev == "placed") intents[r.get("intent")->get("client_order_id")->pystr()] = *r.get("intent");
    else if(ev == "status") {
      std::string cid = S(r.get("client_order_id"));
      const Obj *fq = r.get("filled_qty");
      double q = tr(fq) ? fq->num() : 0.0;
      double prev = last.count(cid) ? last[cid] : 0.0;
      if(q > prev && tr(r.get("filled_price"))) {
        Obj it = intents.count(cid) ? intents[cid] : Obj::new_dict();
        list_of(fills, pid).push_back(fill_of(it, r, r.get("filled_price")->num(), q - prev, cid));
        last[cid] = q;
      }
    } else if(ev == "entry_mode" && !pid.empty()) {
      if(!modes.count(pid)) modes[pid] = val(r.get("mode"));
      if(!decided.count(pid)) decided[pid] = Obj::str(S(r.get("time")));      // when the entry was decided
      if(tr(r.get("levels"))) levels[pid] = *r.get("levels");
    } else if(ev == "stop_moved" && !pid.empty()) stops[pid] = val(r.get("stop_price"));
    if(!pid.empty() && EV.count(ev)) {
      Obj e = Obj::new_dict();
      e.set("event", Obj::str(ev)); e.set("time", Obj::str(S(r.get("time"))));
      const Obj *d = orr({r.get("reason"), r.get("why"), r.get("error"), r.get("stop_price")});
      e.set("detail", Obj::str(cut(tr(d) ? d->pystr() : "", 200)));
      list_of(events, pid).push_back(e);
    }
  }
  std::vector<Obj> out;
  for(auto &t : trades) {
    if(!t.get("Result") || t.get("Result")->pystr() != "Loss") continue;
    std::string pid = t.get("Product")->pystr();
    std::vector<Obj> fs = list_of(fills, pid);
    Obj rec = Obj::new_dict();
    rec.set("book", Obj::str("long")); rec.set("product", Obj::str(pid)); rec.set("side", Obj::str("long"));
    const Obj *en = t.get("Entry");
    rec.set("entry_style", tr(en) ? *en : (modes.count(pid) ? modes[pid] : Obj::none()));
    rec.set("decision_time", decided.count(pid) ? decided[pid] : Obj::none());
    rec.set("exit_plan", val(t.get("Exit_Mode"))); rec.set("exits_text", val(t.get("Exits")));
    Obj ins = Obj::new_list(), outs = Obj::new_list();
    for(auto &f : fs) { std::string sd = S(f.get("side")); if(sd == "BUY") ins.push(f); if(sd == "SELL") outs.push(f); }
    rec.set("entries", ins); rec.set("exits", outs);
    rec.set("plan", levels.count(pid) && levels[pid].truthy() ? levels[pid] : Obj::new_dict());
    rec.set("last_stop", stops.count(pid) ? stops[pid] : Obj::none());
    rec.set("net", val(t.get("Net"))); rec.set("net_pct", R(t.get("Net_Pct"), 6)); rec.set("fees", val(t.get("Fees")));
    rec.set("cost", val(t.get("Cost"))); rec.set("avg_entry", R(t.get("Avg_Buy"), 8)); rec.set("avg_exit", R(t.get("Avg_Sell"), 8));
    Obj evs = Obj::new_list();
    for(auto &e : list_of(events, pid)) evs.push(e);
    rec.set("events", evs);
    out.push_back(rec);
  }
  return out;
}

inline std::vector<Obj> short_trips(const std::vector<Obj> &records) {
  std::map<std::string, Obj> plans, opened;
  std::vector<Obj> out;
  for(auto &r : records) {
    std::string ev = r.get("event") ? r.get("event")->pystr() : "";
    std::string pid = S(r.get("product"));
    if(ev == "entry_placed") plans[pid] = r;
    else if(ev == "entry_filled") opened[pid] = r;
    else if(ev == "closed" && (tr(r.get("pnl")) ? r.get("pnl")->num() : 0.0) < 0) {
      Obj e = opened.count(pid) ? opened[pid] : Obj::new_dict();
      opened.erase(pid);
      Obj p = plans.count(pid) ? plans[pid] : Obj::new_dict();
      Obj ep = val(e.get("price")), xp = val(r.get("price"));
      Obj rec = Obj::new_dict();
      rec.set("book", Obj::str(SHORTS_BOOK)); rec.set("product", tr(p.get("spot")) ? *p.get("spot") : Obj::str(pid)); rec.set("contract", Obj::str(pid));
      rec.set("side", Obj::str("short")); rec.set("entry_style", Obj::str("short below the trigger")); rec.set("exit_plan", Obj::str("bracket"));
      rec.set("exits_text", val(r.get("how")));
      rec.set("decision_time", tr(p.get("time")) ? Obj::str(S(p.get("time"))) : Obj::none());
      Obj en = Obj::new_dict();
      en.set("side", Obj::str("SELL")); en.set("leg", Obj::str("se")); en.set("price", ep); en.set("qty", val(e.get("contracts")));
      en.set("time", Obj::str(S(e.get("time")))); en.set("client_order_id", val(e.get("client_order_id")));
      Obj ex = Obj::new_dict();
      ex.set("side", Obj::str("BUY")); ex.set("leg", val(r.get("how"))); ex.set("price", xp); ex.set("qty", val(e.get("contracts")));
      ex.set("time", Obj::str(S(r.get("time")))); ex.set("client_order_id", Obj::str(""));
      Obj el = Obj::new_list(), xl = Obj::new_list();
      el.push(en); xl.push(ex);
      rec.set("entries", el); rec.set("exits", xl);
      Obj plan = Obj::new_dict();
      for(const char *k : {"trigger", "stop", "target"}) if(p.has(k)) plan.set(k, *p.get(k));
      rec.set("plan", plan); rec.set("last_stop", val(p.get("stop"))); rec.set("net", val(r.get("pnl")));
      Obj np = ep.truthy() && xp.truthy() ? Obj::number(ep.num() / xp.num() - 1) : Obj::none();
      rec.set("net_pct", R(&np, 6));
      double fee = (tr(r.get("fee")) ? r.get("fee")->num() : 0.0) + (tr(e.get("fee")) ? e.get("fee")->num() : 0.0);
      rec.set("fees", R(fee, 6)); rec.set("cost", Obj::none()); rec.set("avg_entry", ep); rec.set("avg_exit", xp);
      rec.set("events", Obj::new_list()); rec.set("spot_entry", Obj::none());
      out.push_back(rec);
    }
  }
  return out;
}

inline Obj news_for(const std::string &product, int64_t since, int64_t until, const std::string &var_dir) {
  std::vector<Obj> out;
  newsdb::Store store(var_dir);
  int64_t day = clock::to_et(since).days, last_day = clock::to_et(until).days;
  for(; day <= last_day; day++) {
    for(auto &it : store.read_day(clock::day_string(day))) {
      int64_t t = et(it.get("time"));
      if(t == NONE_T || !(since <= t && t <= until)) continue;
      const Obj *ps = it.get("products");
      bool has = false;
      if(ps && ps->kind == Obj::LIST) for(auto &x : ps->list) if(x.kind == Obj::STR && x.s == product) has = true;
      if(!has) continue;
      Obj n = Obj::new_dict();
      n.set("time", Obj::str(et_fmt(t, "mdHM"))); n.set("source", val(it.get("source")));
      const Obj *ti = it.get("title");
      n.set("title", Obj::str(cut(tr(ti) ? ti->pystr() : "", 200)));
      n.set("tone", val(it.get("tone"))); n.set("weight", val(it.get("weight")));
      out.push_back(n);
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const Obj &a, const Obj &b) { return a.get("time")->s < b.get("time")->s; });
  Obj l = Obj::new_list();
  for(size_t i = out.size() > MAX_NEWS ? out.size() - MAX_NEWS : 0; i < out.size(); i++) l.push(out[i]);
  return l;
}

inline Obj regime_on(const std::string &day, const std::string &market_dir) {
  Obj best = Obj::none();
  {
    std::ifstream in(market_dir + "/regime_history.jsonl");
    std::string line;
    while(std::getline(in, line)) {
      Obj r;
      try { r = py::loads(line); } catch(...) { continue; }
      if(r.kind != Obj::DICT) continue;
      const Obj *ld = r.get("last_date");
      std::string s = ld ? ld->pystr() : "";
      if(s <= day) best = r;
    }
  }
  if(best.is_none()) {
    try {
      std::ifstream in(market_dir + "/regime.json");
      std::stringstream ss;
      ss << in.rdbuf();
      if(!ss.str().empty()) {
        Obj cur = py::loads(ss.str());
        if(cur.kind == Obj::DICT && cur.get("last_date") && cur.get("last_date")->pystr() == day) best = cur;
      }
    } catch(...) {}
  }
  Obj out = Obj::new_dict();
  for(const char *k : {"state", "drawdown_pct", "fear_greed", "btc_funding_rate"}) out.set(k, best.kind == Obj::DICT ? val(best.get(k)) : Obj::none());
  return out;
}

inline Obj causes(const Obj &rec) {
  std::vector<std::string> out;
  bool shrt = rec.get("side") && rec.get("side")->pystr() == "short";
  std::set<std::string> ev;
  if(const Obj *e = rec.get("events")) for(auto &x : e->list) ev.insert(x.get("event")->pystr());
  if(ev.count("gate_flag")) out.push_back("flagged by the downtrend gate (record only)");
  if(ev.count("rejected") || ev.count("error")) out.push_back("order trouble (a reject or an error on this coin)");
  Obj te = tr(rec.get("tech_entry")) ? *rec.get("tech_entry") : Obj::new_dict();
  const Obj *pr = orr({te.get("price"), rec.get("avg_entry")});
  bool hp = tr(pr);
  double price = hp ? pr->num() : 0;
  const Obj *vw = te.get("vwap"), *sm = te.get("sma50_5m"), *sl = te.get("macd_hist_slope3_5m");
  if(hp && !shrt && ((tr(sm) && price > sm->num() * 1.08) || (tr(vw) && price > vw->num() * 1.03 && sl && !sl->is_none() && sl->num() < 0)))
    out.push_back("chased extended (far over VWAP / SMA50 with momentum fading)");
  if(hp && shrt && tr(vw) && price < vw->num() * 0.97) out.push_back("shorted extended (far under VWAP)");
  // the trend when the trader DECIDED to enter (entry_mode / entry_placed), not at the fill: a limit buy fills on a dip,
  // so at the fill it is nearly always under VWAP (oca_public 519380b)
  Obj td = tr(rec.get("tech_decision")) ? *rec.get("tech_decision") : Obj::new_dict();
  const Obj *dp = td.get("price"), *dv = td.get("vwap"), *de = td.get("ema20_5m"), *dt = td.get("psar_trend_5m");
  if(tr(dp) && tr(dv) && tr(de) && tr(dt)) {
    if(!shrt && dp->num() < dv->num() && dp->num() < de->num() && dt->pystr() == "down")
      out.push_back("decided in a downtrend (under VWAP and EMA20, SAR down when the entry was planned)");
    if(shrt && dp->num() > dv->num() && dp->num() > de->num() && dt->pystr() == "up")
      out.push_back("decided in an uptrend (over VWAP and EMA20, SAR up when the short was planned)");
  }
  std::string against = shrt ? "long" : "short";
  long n_against = 0, n_for = 0;
  if(const Obj *sh = rec.get("candles_entry"))
    for(auto &p : sh->list) {
      std::string d = p.get("direction")->pystr();
      if(d == against) n_against++;
      else if(d != "none") n_for++;
    }
  if(n_against > n_for) out.push_back(std::string(shrt ? "bullish" : "bearish") + " candle at the entry");
  const Obj *btc = rec.get("btc_move_pct");
  if(btc && !btc->is_none() && ((!shrt && btc->num() <= -1.0) || (shrt && btc->num() >= 1.0)))
    out.push_back("BTC moved " + py::f(btc->num(), 1, true) + "% during the trade (the market pulled it)");
  const Obj *p30 = rec.get("price_entry_30m");
  if(tr(rec.get("news")) && tr(p30) && hp && ((!shrt && p30->num() < price) || (shrt && p30->num() > price)))
    out.push_back("news fade (headlines before the entry, then the move reversed)");
  Obj plan = tr(rec.get("plan")) ? *rec.get("plan") : Obj::new_dict();
  const Obj *stp = orr({rec.get("last_stop"), plan.get("stop"), plan.get("Stop_Exit")});
  bool hs = tr(stp);
  double stop = hs ? stp->num() : 0;
  std::vector<double> xs;
  if(const Obj *x = rec.get("exits")) for(auto &f : x->list) if(tr(f.get("price"))) xs.push_back(f.get("price")->num());
  if(hs && !xs.empty() && ((!shrt && *std::min_element(xs.begin(), xs.end()) < stop * 0.99) || (shrt && *std::max_element(xs.begin(), xs.end()) > stop * 1.01)))
    out.push_back("slipped through the stop");
  Obj after = tr(rec.get("after")) ? *rec.get("after") : Obj::new_dict();
  const Obj *en = rec.get("avg_entry"), *ax = rec.get("avg_exit");
  if(hs && tr(en) && std::fabs(en->num() - stop) / en->num() < 0.015 && tr(ax)) {
    const Obj *back = after.get(shrt ? "max_down_60m_pct" : "max_up_60m_pct");
    if(back && !back->is_none() && ((!shrt && ax->num() * (1 + back->num() / 100) > en->num()) || (shrt && ax->num() * (1 + back->num() / 100) < en->num())))
      out.push_back("stop too tight (back past the entry within 60 min)");
  }
  if(tr(rec.get("weekend"))) out.push_back("weekend (thin books; weekends lost in the 30 day study)");
  const Obj *rg = rec.get("regime");
  if(tr(rg) && rg->get("state") && rg->get("state")->kind == Obj::STR && (rg->get("state")->s == "bear" || rg->get("state")->s == "winter") && !shrt)
    out.push_back(rg->get("state")->s == "winter" ? "crypto winter regime" : "bear market regime");
  std::string text = tr(rec.get("exits_text")) ? rec.get("exits_text")->pystr() : "";
  if(text.find("flatten") != std::string::npos) {
    const Obj *t1 = orr({plan.get("Sell_Target_1"), plan.get("target")});
    out.push_back(std::string("flatten at the end of the day") + (tr(t1) ? " (never reached Target 1)" : ""));
  }
  if(out.empty()) out.push_back("stop hit (no rule matched)");
  Obj l = Obj::new_list();
  for(auto &s : out) l.push(Obj::str(s));
  return l;
}

inline std::string narrative(const Obj &rec) {
  std::string cs;
  if(const Obj *c = rec.get("causes")) for(size_t i = 0; i < c->list.size(); i++) cs += (i ? "; " : "") + c->list[i].pystr();
  const Obj *es = rec.get("entry_style"), *it = rec.get("entry_time"), *xt = rec.get("exit_time");
  return S(rec.get("product")) + " " + S(rec.get("side")) + " (" + S(rec.get("mode")) + "): " + (tr(es) ? es->pystr() : "entered") + " at " +
         S(rec.get("avg_entry")) + " " + (tr(it) ? it->pystr() : "?") + ", out at " + S(rec.get("avg_exit")) + " " + (tr(xt) ? xt->pystr() : "?") +
         ", net " + S(rec.get("net")) + "; likely: " + cs + ".";
}

struct Summary { size_t losses = 0; Obj net; std::vector<std::pair<std::string, long>> causes; };
inline Summary summary(const std::vector<Obj> &recs) {
  Summary s;
  std::map<std::string, long> by;
  std::vector<std::string> order;
  py::Sum sum;
  bool any_float = false;
  for(auto &r : recs) {
    if(const Obj *c = r.get("causes"))
      for(auto &x : c->list) {
        std::string k = x.pystr();
        size_t p = k.find(" (");
        if(p != std::string::npos) k = k.substr(0, p);
        by[k]++;
      }
    const Obj *n = r.get("net");
    if(tr(n)) { sum.add(n->num()); if(n->kind == Obj::FLOAT) any_float = true; }
  }
  (void)any_float;
  s.losses = recs.size();
  s.net = R(sum.value(), 2);
  for(auto &kv : by) s.causes.push_back(kv);
  std::stable_sort(s.causes.begin(), s.causes.end(), [](const std::pair<std::string, long> &a, const std::pair<std::string, long> &b) {
    if(a.second != b.second) return a.second > b.second;
    return a.first < b.first;
  });
  return s;
}

inline std::string fmt_tech(const Obj &t) {
  static const char *keys[] = {"price", "vwap", "ema9_5m", "ema20_5m", "sma50_5m", "rsi14_5m", "macd_hist_5m", "macd_hist_slope3_5m",
                               "psar_trend_5m", "rel_volume_5m", "pct_from_hod", "pct_from_lod", "pct_from_day_open"};
  std::string o;
  for(auto k : keys) { const Obj *v = t.get(k); if(v && !v->is_none()) o += (o.empty() ? "" : ", ") + std::string(k) + " " + v->pystr(); }
  return o.empty() ? "no bars" : o;
}

inline Obj sorted(const Obj &o) {
  if(o.kind == Obj::DICT) {
    std::vector<std::pair<std::string, Obj>> v = o.dict;
    std::sort(v.begin(), v.end(), [](const std::pair<std::string, Obj> &a, const std::pair<std::string, Obj> &b) { return a.first < b.first; });
    Obj out = Obj::new_dict();
    for(auto &kv : v) out.set(kv.first, sorted(kv.second));
    return out;
  }
  if(o.kind == Obj::LIST) { Obj out = Obj::new_list(); for(auto &x : o.list) out.push(sorted(x)); return out; }
  return o;
}

inline void write_md(const std::string &path, const std::string &day, const std::string &book, const std::vector<Obj> &recs) {
  Summary s = summary(recs);
  std::string cs;
  for(size_t i = 0; i < s.causes.size(); i++) cs += (i ? ", " : "") + s.causes[i].first + " " + std::to_string(s.causes[i].second);
  std::vector<std::string> lines = {"# Loss review " + day + " (" + book + ")", "", "INTERNAL ONLY. Data analysis, not financial advice. Patterns, not predictions.", "",
                                    std::to_string(s.losses) + " losses, net " + s.net.pystr() + ". Likely causes: " + (cs.empty() ? "none" : cs) + ".", ""};
  for(auto &r : recs) {
    lines.push_back("## " + S(r.get("product")) + " " + S(r.get("side")) + ", net " + S(r.get("net")) + " (" + S(r.get("net_pct")) + ")");
    lines.push_back("");
    lines.push_back(r.get("narrative") ? r.get("narrative")->pystr() : "");
    lines.push_back("");
    const Obj *rg = r.get("regime");
    std::string reg = tr(rg) && tr(rg->get("state")) ? "; regime " + rg->get("state")->pystr() : "";
    lines.push_back("- Entry style " + S(r.get("entry_style")) + ", exit plan " + S(r.get("exit_plan")) + ", exits " + S(r.get("exits_text")) + "; held " +
                    S(r.get("held_min")) + " min" + (tr(r.get("weekend")) ? "; weekend" : "") + reg);
    lines.push_back("- Plan: " + sorted(val(r.get("plan"))).dumps() + "; last stop " + S(r.get("last_stop")));
    for(const char *k : {"entries", "exits"})
      if(const Obj *fs = r.get(k))
        for(auto &f : fs->list)
          lines.push_back("- " + S(f.get("time")) + " " + S(f.get("side")) + " " + S(f.get("qty")) + " at " + S(f.get("price")) + " (" + S(f.get("leg")) + ", " +
                          S(f.get("client_order_id")) + ")");
    {
      const Obj *dtm = r.get("decision_time");
      std::string d = tr(dtm) ? dtm->pystr() : "?";
      d = d.size() > 11 ? d.substr(11, 8) : "";
      lines.push_back("- Technicals when the entry was planned (" + d + "): " + fmt_tech(tr(r.get("tech_decision")) ? *r.get("tech_decision") : Obj::new_dict()));
    }
    lines.push_back("- Technicals at entry: " + fmt_tech(tr(r.get("tech_entry")) ? *r.get("tech_entry") : Obj::new_dict()));
    lines.push_back("- Technicals at exit: " + fmt_tech(tr(r.get("tech_exit")) ? *r.get("tech_exit") : Obj::new_dict()));
    auto names = [](const Obj *l) {
      std::string o;
      if(l) for(auto &p : l->list) o += (o.empty() ? "" : ", ") + p.get("name")->pystr();
      return o.empty() ? std::string("none") : o;
    };
    lines.push_back("- Candles at entry: " + names(r.get("candles_entry")) + "; at exit: " + names(r.get("candles_exit")));
    std::string su;
    if(const Obj *l = r.get("setups_before")) for(auto &x : l->list) su += (su.empty() ? "" : ", ") + x.get("setup")->pystr() + " " + x.get("time")->pystr();
    lines.push_back("- Hourly setups in the 6 h before: " + (su.empty() ? std::string("none") : su));
    lines.push_back("- BTC during the trade: " + S(r.get("btc_move_pct")) + "%");
    std::string af;
    if(const Obj *a = r.get("after")) { Obj sa = sorted(*a); for(auto &kv : sa.dict) af += (af.empty() ? "" : ", ") + kv.first + " " + kv.second.pystr(); }
    lines.push_back("- After the exit: " + af);
    std::string evs;
    if(const Obj *l = r.get("events"))
      for(auto &e : l->list) evs += (evs.empty() ? "" : "; ") + e.get("time")->pystr() + " " + e.get("event")->pystr() + " " + e.get("detail")->pystr();
    lines.push_back("- Events: " + (evs.empty() ? std::string("none") : evs));
    const Obj *news = r.get("news");
    size_t nn = news ? news->list.size() : 0;
    lines.push_back(nn ? "- News (" + std::to_string(nn) + "):" : "- News: none");
    if(news)
      for(auto &n : news->list)
        lines.push_back("  - " + n.get("time")->pystr() + " " + S(n.get("source")) + ": " + n.get("title")->pystr() + " (" + S(n.get("tone")) + " " +
                        S(n.get("weight")) + ")");
    lines.push_back("");
  }
  std::string text;
  for(size_t i = 0; i < lines.size(); i++) text += (i ? "\n" : "") + lines[i];
  text += "\n";
  std::string tmp = path.substr(0, path.size() - 3) + ".md.tmp";
  { std::ofstream f(tmp, std::ios::binary); f << text; }
  std::filesystem::rename(tmp, path);
}

inline std::map<std::string, Obj> load_records(const std::string &path) {
  std::map<std::string, Obj> out;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) {
    Obj r;
    try { r = py::loads(line); } catch(...) { continue; }
    if(r.kind == Obj::DICT && tr(r.get("id"))) out[r.get("id")->pystr()] = r;
  }
  return out;
}

// bars(product, granularity, start, end) -> CANDLE rows (the bar store, or a replay)
using BarsFn = std::function<std::vector<py::Row>(const std::string &, const std::string &, int64_t, int64_t)>;

struct Env { std::string trading, var_dir; };

inline std::vector<Obj> review(const std::string &day, const std::string &mode, const Env &env, const BarsFn &bars, int64_t now, bool force) {
  int y, m, d;
  sscanf(day.c_str(), "%4d-%2d-%2d", &y, &m, &d);
  int64_t d0 = clock::et_to_utc(y, (unsigned)m, (unsigned)d, 0, 0, 0);
  bool weekend = clock::weekday_of_days(clock::days_from_civil(y, (unsigned)m, (unsigned)d)) >= 5;
  Obj regime = regime_on(day, env.var_dir + "/oca_market");
  std::map<std::pair<std::string, std::string>, Frame> cache;
  auto frames = [&](const std::string &product, const std::string &gran) -> const Frame & {
    auto k = std::make_pair(product, gran);
    auto it = cache.find(k);
    if(it != cache.end()) return it->second;
    int64_t back = gran == "ONE_HOUR" ? 3 * 86400 : 86400;
    Frame f;
    try { f = patterns::to_frame(bars(product, gran, d0 - back, std::min(d0 + 86400, now))); } catch(...) { f = Frame(); }
    return cache[k] = f;
  };
  std::vector<Obj> written;
  for(std::string book : {mode, std::string(SHORTS_BOOK)}) {
    std::string lp = env.trading + "/coinbase/" + book + "/" + day + ".jsonl";
    if(!std::filesystem::exists(lp)) continue;
    std::vector<Obj> recs;
    {
      std::ifstream in(lp);
      std::string line;
      while(std::getline(in, line)) { try { recs.push_back(py::loads(line)); } catch(...) {} }
    }
    std::string out_dir = env.trading + "/coinbase/" + book + "/losses", jpath = out_dir + "/" + day + ".jsonl";
    auto have = load_records(jpath);
    std::vector<Obj> trips = book == SHORTS_BOOK ? short_trips(recs) : long_trips(recs, day, lp);
    std::map<std::string, int> seq;
    std::vector<Obj> current;
    for(auto &t : trips) {
      std::string product = t.get("product")->pystr();
      int n = ++seq[product];
      std::string rid = "loss:" + day + ":" + book + ":" + product + ":" + std::to_string(n);
      auto old = have.find(rid);
      if(old != have.end() && tr(old->second.get("final")) && !force) { current.push_back(old->second); continue; }
      const Obj &ens = *t.get("entries"), &exs = *t.get("exits");
      int64_t t_in = ens.list.empty() ? NONE_T : et(ens.list[0].get("time"));
      int64_t t_out = exs.list.empty() ? NONE_T : et(exs.list.back().get("time"));
      const Frame &df = frames(product, "FIVE_MINUTE");
      const Frame &btc = frames("BTC-USD", "FIVE_MINUTE");
      const Frame &hourly = frames(product, "ONE_HOUR");
      Obj p_in = ens.list.empty() ? Obj::none() : val(ens.list[0].get("price"));
      Obj p_out = exs.list.empty() ? Obj::none() : val(exs.list.back().get("price"));
      bool shrt = t.get("side")->pystr() == "short";
      if(shrt) {
        double v;
        if(price_at(df, t_in, v) && v) p_in = Obj::number(v);
        if(price_at(df, t_out, v) && v) p_out = Obj::number(v);
      }
      Obj rec = t;
      rec.set("id", Obj::str(rid)); rec.set("day", Obj::str(day)); rec.set("mode", Obj::str(book)); rec.set("weekend", Obj::boolean(weekend));
      rec.set("regime", regime);
      rec.set("entry_time", t_in != NONE_T ? Obj::str(et_fmt(t_in, "HMS")) : Obj::none());
      rec.set("exit_time", t_out != NONE_T ? Obj::str(et_fmt(t_out, "HMS")) : Obj::none());
      rec.set("held_min", t_in != NONE_T && t_out != NONE_T ? R((double)(t_out - t_in) / 60, 1) : Obj::none());
      rec.set("tech_entry", p_in.truthy() ? technicals(df, t_in, p_in.num(), day) : Obj::new_dict());
      int64_t t_dec = et(t.get("decision_time"));
      double p_dec = 0;
      bool hp_dec = price_at(df, t_dec, p_dec) && p_dec;
      rec.set("tech_decision", hp_dec ? technicals(df, t_dec, p_dec, day) : Obj::new_dict());
      rec.set("tech_exit", p_out.truthy() ? technicals(df, t_out, p_out.num(), day) : Obj::new_dict());
      rec.set("candles_entry", candles_at(df, t_in)); rec.set("candles_exit", candles_at(df, t_out));
      rec.set("setups_before", setups_before(hourly, t_in));
      double b_in = 0, b_out = 0;
      bool hb_in = price_at(btc, t_in, b_in), hb_out = price_at(btc, t_out, b_out);
      rec.set("btc_move_pct", hb_in && hb_out && b_in && b_out ? R((b_out / b_in - 1) * 100, 2) : Obj::none());
      double p30 = 0;
      bool h30 = t_in != NONE_T && price_at(df, t_in + 1800, p30);
      rec.set("price_entry_30m", h30 ? R(p30, 8) : Obj::none());
      rec.set("news", t_in != NONE_T && t_out != NONE_T ? news_for(product, t_in - 24 * 3600, t_out, env.var_dir) : Obj::new_list());
      rec.set("after", after_exit(df, t_out, p_out.truthy() ? p_out.num() : 0.0, day, now));
      rec.set("causes", causes(rec));
      rec.set("final", Obj::boolean(rec.get("after")->get("complete")->truthy()));
      rec.set("reviewed_at", Obj::str(clock::stamp(now)));
      rec.set("narrative", Obj::str(narrative(rec)));
      std::filesystem::create_directories(out_dir);
      std::ofstream f(jpath, std::ios::app | std::ios::binary);
      f << sorted(rec).dumps() << "\n";
      current.push_back(rec);
    }
    if(!current.empty()) write_md(out_dir + "/" + day + ".md", day, book, current);
    written.insert(written.end(), current.begin(), current.end());
  }
  return written;
}

}  // namespace loss
}  // namespace oca

#endif  // __OCA_TRADER_LOSS_REVIEW_H__
