// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/08/2026
// Date Last Modified: 12/08/2026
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
// early_signals.h: the entry gates from the 12/08 early-signals study (claude_code_docs oca_move_signals_20261208,
// doc https://claude.ai/artifact/RrHd82wMmnv72Sqhv2NULA; personal 12/08 "Lets get started"). Each gate is a
// trade_settings.json key: off (default) / record (a gate_flag line, the entry goes ahead) / block (refused).
//
//   chase_gate   no long on a coin up chase_max_change_24h or more in 24 hours (the CIP Change_24h read), or whose
//                last hour of 5 minute bars ran chase_volume_x times its normal volume without buyers in charge
//                (prints buy share under flow_min_buy_share). Study: CIP day buys came at a median +4.1% in 24h
//                on 3.1x volume and were -2.9% 12 hours later.
//   flow_gate    a long needs the last flow_window_min minutes of trade prints (var/oca_market/trades) at
//                flow_min_buy_share buys or more and a bid-heavy book (var/oca_market/books: 2% bid depth over ask
//                depth >= flow_min_book_ratio). Study: such hours were +2.6% 12 hours later (both weeks).
//   btc_gate     no new long when BTC fell btc_drop_4h_pct or more over its last 4 closed hourly bars (66% of alt
//                crashes came with BTC's, in the same minutes), or inside no_long_start .. no_long_end ET (04:00 to
//                08:00 ET held 35% of all drops).
//   unlock_gate  no long from unlock_days_before days ahead of a token unlock through its end, from
//                $OCA_DATA/etc/oca_unlocks.json: {"unlocks": [{"product": "PUMP-USD", "start": "2026-12-11",
//                "end": "2026-12-14", "note": "...", "source": "..."}]}.
// btc_crash (btc_crash_cancel, the 12/23 simulator night: a DOGE buy ladder filled all 3 legs while BTC fell 6.5% in
// 20 minutes) reads BTC's closed 5 minute bars of the last btc_crash_min minutes; the trader cancels its working buys.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_EARLY_SIGNALS_H__
#define __OCA_TRADER_EARLY_SIGNALS_H__

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "planner.h"
#include "pyobj.h"

namespace oca {
namespace trader {
namespace early {

// YYYY-MM-DDTHH:MM:SS[.ffffff]Z -> unix seconds (0 = unreadable)
inline int64_t parse_utc(const std::string &s) {
  int y, mo, d, hh, mm, ss;
  if(sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &hh, &mm, &ss) != 6) return 0;
  return clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + hh * 3600 + mm * 60 + ss;
}

// the JSON lines of <dir>/<ET day>/<product>.jsonl for today and yesterday (ET days), oldest first
inline std::vector<py::Obj> day_lines(const std::string &dir, const std::string &product, int64_t now) {
  std::vector<py::Obj> out;
  int64_t today = clock::oca_day(now);
  for(int64_t d = today - 1; d <= today; d++) {
    std::ifstream in(dir + "/" + clock::day_string(d) + "/" + product + ".jsonl");
    std::string line;
    while(std::getline(in, line)) {
      if(line.empty()) continue;
      try { out.push_back(py::loads(line)); } catch(...) {}
    }
  }
  return out;
}

inline double fnum(const py::Obj &o, const char *k) {
  const py::Obj *v = o.kind == py::Obj::DICT ? o.get(k) : nullptr;
  if(!v) return NAN;
  if(v->kind == py::Obj::FLOAT) return v->f;
  if(v->kind == py::Obj::INT) return (double)v->i;
  return NAN;
}
inline std::string fstr(const py::Obj &o, const char *k) {
  const py::Obj *v = o.kind == py::Obj::DICT ? o.get(k) : nullptr;
  return v && v->kind == py::Obj::STR ? v->s : "";
}

// order flow over the last window_min minutes: the mean prints buy share and the mean 2% book depth ratio
struct Flow { int prints = 0, books = 0; double buy_share = NAN, book_ratio = NAN; };
inline Flow flow(const std::string &market_dir, const std::string &product, int64_t now, long long window_min) {
  Flow f;
  if(market_dir.empty()) return f;
  int64_t from = now - window_min * 60;
  double bs = 0, lr = 0;
  for(auto &o : day_lines(market_dir + "/trades", product, now)) {
    int64_t t = parse_utc(fstr(o, "time"));
    double b = fnum(o, "buy_share");
    if(t >= from && t <= now && b == b) { bs += b; f.prints++; }
  }
  for(auto &o : day_lines(market_dir + "/books", product, now)) {
    int64_t t = parse_utc(fstr(o, "time"));
    double b = fnum(o, "bid_depth_2pct_usd"), a = fnum(o, "ask_depth_2pct_usd");
    if(t >= from && t <= now && b > 0 && a > 0) { lr += std::log(b / a); f.books++; }
  }
  if(f.prints) f.buy_share = bs / f.prints;
  if(f.books) f.book_ratio = std::exp(lr / f.books);      // the geometric mean of bid / ask depth
  return f;
}

// the last hour of 5 minute bars against the bars before it (NAN with under 4 hours of bars)
inline double last_hour_volume_x(const Bars *b) {
  if(!b || b->size() < 48) return NAN;
  size_t n = b->size();
  double last = 0, before = 0;
  for(size_t i = n - 12; i < n; i++) last += b->volume[i];
  for(size_t i = 0; i < n - 12; i++) before += b->volume[i];
  before /= (double)(n - 12);
  return before > 0 ? last / (12 * before) : NAN;
}

// BTC's change over its last 4 closed hourly bars (var/oca_market/candles/ONE_HOUR); NAN when unknown
inline double btc_change_4h(const std::string &market_dir, int64_t now) {
  if(market_dir.empty()) return NAN;
  std::vector<std::pair<int64_t, double>> c;
  for(auto &o : day_lines(market_dir + "/candles/ONE_HOUR", "BTC-USD", now)) {
    int64_t t = parse_utc(fstr(o, "start"));
    double x = fnum(o, "close");
    if(t && t + 3600 <= now && x > 0) c.push_back({t, x});
  }
  std::sort(c.begin(), c.end());
  if(c.size() < 5 || now - (c.back().first + 3600) > 2 * 3600) return NAN;    // stale bars: no read
  return c.back().second / c[c.size() - 5].second - 1;
}

// BTC's last close against the highest high of its closed 5 minute bars of the last `minutes` minutes
// (var/oca_market/candles/FIVE_MINUTE, market_follow's cache); NAN when unknown (under 3 bars, or the newest bar
// closed over 15 minutes ago)
inline double btc_crash(const std::string &market_dir, int64_t now, long long minutes) {
  if(market_dir.empty()) return NAN;
  struct B { int64_t t; double h, x; };
  std::vector<B> c;
  for(auto &o : day_lines(market_dir + "/candles/FIVE_MINUTE", "BTC-USD", now)) {
    int64_t t = parse_utc(fstr(o, "start"));
    double h = fnum(o, "high"), x = fnum(o, "close");
    if(t && t + 300 <= now && t >= now - minutes * 60 - 300 && x > 0 && h > 0) c.push_back({t, h, x});
  }
  std::stable_sort(c.begin(), c.end(), [](const B &a, const B &b) { return a.t < b.t; });
  if(c.size() < 3 || now - (c.back().t + 300) > 15 * 60) return NAN;
  double hi = 0;
  for(auto &b : c) hi = std::max(hi, b.h);
  return c.back().x / hi - 1;
}

// "HH:MM" -> minutes (-1 = none)
inline int hhmm(const std::string &s) {
  int h, m;
  return sscanf(s.c_str(), "%d:%d", &h, &m) == 2 ? h * 60 + m : -1;
}
inline bool in_et_window(int64_t now, const std::string &start, const std::string &end) {
  int a = hhmm(start), b = hhmm(end);
  if(a < 0 || b < 0 || a == b) return false;
  clock::Local l = clock::to_et(now);
  int m = l.hour * 60 + l.minute;
  return a < b ? (m >= a && m < b) : (m >= a || m < b);
}

// a token unlock near: the file's entry for the product whose window (start - days_before .. end) holds today
inline std::string unlock_near(const std::string &path, const std::string &product, int64_t now, long long days_before) {
  std::ifstream in(path, std::ios::binary);
  if(!in) return "";
  std::stringstream ss;
  ss << in.rdbuf();
  py::Obj doc;
  try { doc = py::loads(ss.str()); } catch(...) { return ""; }
  const py::Obj *list = doc.kind == py::Obj::DICT ? doc.get("unlocks") : nullptr;
  if(!list || list->kind != py::Obj::LIST) return "";
  std::string today = clock::day_string(clock::oca_day(now));
  for(auto &u : list->list) {
    if(fstr(u, "product") != product) continue;
    std::string s = fstr(u, "start"), e = fstr(u, "end");
    if(e.empty()) e = s;
    int y, mo, d;
    if(sscanf(s.c_str(), "%d-%d-%d", &y, &mo, &d) != 3) continue;
    std::string from = clock::day_string(clock::days_from_civil(y, (unsigned)mo, (unsigned)d) - days_before);
    if(today >= from && today <= e) {
      std::string note = fstr(u, "note");
      return "token unlock " + s + (e != s ? " to " + e : "") + (note.empty() ? "" : " (" + note + ")");
    }
  }
  return "";
}

inline std::string pct(double x) {
  char b[32];
  snprintf(b, sizeof(b), "%+.1f%%", 100 * x);
  return b;
}

}  // namespace early
}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_EARLY_SIGNALS_H__
