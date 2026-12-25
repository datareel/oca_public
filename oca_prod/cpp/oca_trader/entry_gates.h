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
// entry_gates.h: entry gates measured before they act (oca_public python/oca_trader/entry_gates.py's twin, byte for
// byte in the ledger). downtrend: "no buys in a downtrend". On the trader's 5 minute bars of the cycle (the last 3
// hours it loads), with at least 20 bars:
//
//     flagged when  last close < VWAP of the bars (typical price x volume)  and  < EMA20 (span 20, adjust=False)
//                   and  Wilder's Parabolic SAR (0.02 / 0.02 / 0.2) trend is down
//
// Setting downtrend_gate (trade_settings.json, a risk key: live keeps the default): record (default: a `gate_flag`
// ledger line, the entry goes ahead), block (the entry is refused with the reason; only with the owner's OK), off.
//
// regime: "no new longs in a bear market" (owner 11/23, after the 11/19-11/23 losses: BTC -25% and 74 of 80 coins
// down over the month; every long setup lost in replay, even with no fees). Reads the market regime file
// ($OCAvar/oca_market/regime.json, oca_market_db/regime.h): flagged when its state (the override when one is set) is
// bear or winter (regime v2, 11/24). A missing or unreadable file flags nothing. Setting regime_gate: record (default) / block / off, like
// downtrend_gate; live keeps the default. Futures shorts never read it. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_ENTRY_GATES_H__
#define __OCA_TRADER_ENTRY_GATES_H__

#include <cmath>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "pd.h"
#include "planner.h"
#include "py_fmt.h"
#include "pyobj.h"

namespace oca {
namespace trader {

struct GateFlag { std::string reason, sar; double price = 0, vwap = 0, ema20 = 0; };

// loss_review._psar's trend: 'up' | 'down' of the last bar ("" with fewer than 3 bars)
inline std::string psar_trend(const Bars &b, double af0 = 0.02, double step = 0.02, double amax = 0.2) {
  size_t n = b.size();
  if(n < 3) return "";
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
  return up ? "up" : "down";
}

// entry_gates.downtrend(bars): true + the flag when the coin is in a downtrend on its 5 minute bars
inline bool downtrend(const Bars *b, GateFlag &out) {
  if(!b || b->size() < 20) return false;
  size_t n = b->size();
  pd::Series tp(n), tv(n);
  for(size_t i = 0; i < n; i++) { tp[i] = (b->high[i] + b->low[i] + b->close[i]) / 3; tv[i] = tp[i] * b->volume[i]; }
  double vs = pd::np_sum(b->volume);
  if(vs <= 0) return false;
  double vwap = pd::np_sum(tv) / vs;
  double ema20 = pd::ewm_mean(b->close, pd::alpha_from_span(20)).back();
  std::string sar = psar_trend(*b);
  double price = b->close.back();
  if(price < vwap && price < ema20 && sar == "down") {
    out.reason = "downtrend: " + py::g(price, 6) + " under VWAP " + py::g(vwap, 6) + " and EMA20 " + py::g(ema20, 6) + ", SAR down";
    out.price = price; out.vwap = py::round(vwap, 10); out.ema20 = py::round(ema20, 10); out.sar = sar;
    return true;
  }
  return false;
}

// market_character(bars): who is moving the coin on its recent 5 minute bars (owner 11/23: "recognize when the BOTs
// are dominating the charts"; panic selling and FOMO buying are the humans). With 12+ bars, ATR = the mean bar range,
// rvol = the last 3 bars' mean volume over all bars' mean volume, run = the same-colour bars at the end (+ green,
// - red; a doji ends it), dist = (last close - VWAP) / ATR:
//   panic   run <= -3, rvol >= 2.5, dist <= -2      fomo   run >= 3, rvol >= 2.5, dist >= 2
//   bot     rvol <= 1.2, |dist| <= 0.5, every range of the last 12 bars <= 1.5 ATR        normal  anything else
// "" = unknown (too few bars, no range or no volume). Recorded as the Market_Character read; patterns, not predictions.
inline std::string market_character(const Bars *b) {
  if(!b || b->size() < 12) return "";
  size_t n = b->size();
  pd::Series rng(n), tp(n), tv(n);
  for(size_t i = 0; i < n; i++) {
    rng[i] = b->high[i] - b->low[i];
    tp[i] = (b->high[i] + b->low[i] + b->close[i]) / 3; tv[i] = tp[i] * b->volume[i];
  }
  double atr = pd::mean(rng), vall = pd::mean(b->volume), vs = pd::np_sum(b->volume);
  if(!(atr > 0) || !(vall > 0) || !(vs > 0)) return "";
  double rvol = pd::mean(b->volume, n - 3, n) / vall;
  double vwap = pd::np_sum(tv) / vs, dist = (b->close[n - 1] - vwap) / atr;
  long run = 0;
  for(size_t i = n; i-- > 0;) {
    int c = b->close[i] > b->open[i] ? 1 : b->close[i] < b->open[i] ? -1 : 0;
    if(c == 0 || (run != 0 && (c > 0) != (run > 0))) break;
    run += c;
  }
  if(run <= -3 && rvol >= 2.5 && dist <= -2) return "panic";
  if(run >= 3 && rvol >= 2.5 && dist >= 2) return "fomo";
  bool calm = true;
  for(size_t i = n - 12; i < n; i++) if(rng[i] > 1.5 * atr) calm = false;
  if(rvol <= 1.2 && std::fabs(dist) <= 0.5 && calm) return "bot";
  return "normal";
}

// breaking news (owner 11/23): the newest bearish headline of oca_news breaking.json ($OCAvar/oca_news, the strong
// headlines of the last 2 hours) that names the coin or is market wide. Setting news_gate: record (default) / block /
// off; live keeps record.
struct NewsFlag { std::string reason, title, source, time; bool market_wide = false; };

inline bool breaking_news(const std::string &path, const std::string &product, NewsFlag &out) {
  if(path.empty()) return false;
  std::ifstream in(path, std::ios::binary);
  if(!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  py::Obj doc;
  try { doc = py::loads(ss.str()); } catch(...) { return false; }
  const py::Obj *items = doc.kind == py::Obj::DICT ? doc.get("items") : nullptr;
  if(!items || items->kind != py::Obj::LIST) return false;
  for(size_t i = items->list.size(); i-- > 0;) {
    const py::Obj &it = items->list[i];
    if(it.kind != py::Obj::DICT || !it.get("tone") || it.get("tone")->pystr() != "bearish") continue;
    bool wide = it.get("market_wide") && it.get("market_wide")->truthy(), mine = false;
    const py::Obj *pr = it.get("products");
    if(pr && pr->kind == py::Obj::LIST) for(auto &p : pr->list) if(p.pystr() == product) mine = true;
    if(!mine && !wide) continue;
    out.title = it.get("title") ? it.get("title")->pystr() : ""; out.source = it.get("source") ? it.get("source")->pystr() : "";
    out.time = it.get("time") ? it.get("time")->pystr() : ""; out.market_wide = !mine;
    out.reason = std::string(mine ? "breaking news on the coin: " : "breaking market news: ") + out.title + " (" + out.source + ")";
    return true;
  }
  return false;
}

// news_exit (the 12/23 simulator night: a DOGE hack ALERT came at 23:02, the stop gapped 3.2% under at 23:10): the
// breaking.json items (the strong headlines of the last 2 hours, oca_news) that make a held coin a sell: bearish,
// weight 3, a hack / delisting / insolvency tag, naming a coin in `held`. (product, item), oldest first.
inline std::vector<std::pair<std::string, py::Obj>> news_exits(const std::string &path, const std::set<std::string> &held) {
  std::vector<std::pair<std::string, py::Obj>> out;
  if(path.empty() || held.empty()) return out;
  std::ifstream in(path, std::ios::binary);
  if(!in) return out;
  std::stringstream ss;
  ss << in.rdbuf();
  py::Obj doc;
  try { doc = py::loads(ss.str()); } catch(...) { return out; }
  const py::Obj *items = doc.kind == py::Obj::DICT ? doc.get("items") : nullptr;
  if(!items || items->kind != py::Obj::LIST) return out;
  for(auto &it : items->list) {
    if(it.kind != py::Obj::DICT || !it.get("tone") || it.get("tone")->pystr() != "bearish") continue;
    const py::Obj *w = it.get("weight"), *tg = it.get("tags"), *pr = it.get("products");
    if(!w || !(w->kind == py::Obj::INT || w->kind == py::Obj::FLOAT) || w->num() < 3) continue;
    if(!tg || tg->kind != py::Obj::LIST || !pr || pr->kind != py::Obj::LIST) continue;
    bool tagged = false;
    for(auto &t : tg->list) if(t.kind == py::Obj::STR && (t.s == "hack" || t.s == "delisting" || t.s == "insolvency")) tagged = true;
    if(!tagged) continue;
    for(auto &p : pr->list) if(p.kind == py::Obj::STR && held.count(p.s)) out.push_back({p.s, it});
  }
  return out;
}

// the regime file's state ("" when missing or unreadable): picks the settings overlay (trade_settings_<state>.json)
inline std::string regime_state(const std::string &path) {
  if(path.empty()) return "";
  std::ifstream in(path, std::ios::binary);
  if(!in) return "";
  std::stringstream ss;
  ss << in.rdbuf();
  try {
    py::Obj r = py::loads(ss.str());
    const py::Obj *st = r.kind == py::Obj::DICT ? r.get("state") : nullptr;
    return st && st->kind == py::Obj::STR ? st->s : "";
  } catch(...) { return ""; }
}

// the regime file's Fear & Greed value (-1 when missing)
inline long long regime_fear_greed(const std::string &path) {
  if(path.empty()) return -1;
  std::ifstream in(path, std::ios::binary);
  if(!in) return -1;
  std::stringstream ss;
  ss << in.rdbuf();
  try {
    py::Obj r = py::loads(ss.str());
    const py::Obj *fg = r.kind == py::Obj::DICT ? r.get("fear_greed") : nullptr;
    return fg && fg->kind == py::Obj::INT ? fg->i : -1;
  } catch(...) { return -1; }
}

struct RegimeFlag { std::string reason, state; double drawdown_pct = 0; };

// entry_gates.bear_regime(path): true + the flag when the regime file says bear
inline bool bear_regime(const std::string &path, RegimeFlag &out) {
  if(path.empty()) return false;
  std::ifstream in(path, std::ios::binary);
  if(!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  py::Obj r;
  try { r = py::loads(ss.str()); } catch(...) { return false; }
  if(r.kind != py::Obj::DICT) return false;
  const py::Obj *st = r.get("state");
  if(!st || st->kind != py::Obj::STR || (st->s != "bear" && st->s != "winter")) return false;
  const py::Obj *dd = r.get("drawdown_pct");
  double d = dd && (dd->kind == py::Obj::FLOAT || dd->kind == py::Obj::INT) ? (dd->kind == py::Obj::FLOAT ? dd->f : (double)dd->i) : 0.0;
  out.state = st->s; out.drawdown_pct = py::round(d, 2);
  out.reason = std::string(st->s == "winter" ? "crypto winter" : "bear market regime") + ": BTC " + py::f(d, 1) + "% under its high, no new longs";
  return true;
}

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_ENTRY_GATES_H__
