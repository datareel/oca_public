// ----------------------------------------------------------- //
// C++ Source Code File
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
// oca_cip_parity: prints what the C++ CIP computes from CANDLE rows, one value per line as Python's repr writes it,
// for the byte comparison with oca_public's oca_cip (automate/tests/cip_parity.py).
//
//   oca_cip_parity indicators CANDLES.jsonl     every indicator column of every bar (intraday VWAP)
//   oca_cip_parity daily CANDLES.jsonl          the US Eastern day bars
//   oca_cip_parity peak CANDLES.jsonl           the hour-of-week profile and the peak windows
// ----------------------------------------------------------- //

#include <iostream>
#include <map>
#include <string>

#include "bars.h"
#include "indicators.h"
#include "peak.h"
#include "py_json.h"

using namespace oca;

static cip::Frame load(const std::string &path) {
  std::map<int64_t, py::Row> by_time;          // index duplicates keep the last; sorted by time
  for(auto &r : bars::read_lines(path)) by_time[records::parse_utc(r.s("start"))] = r;
  cip::Frame f;
  for(auto &kv : by_time) {
    f.time.push_back(kv.first);
    f.open.push_back(kv.second.f("open")); f.high.push_back(kv.second.f("high")); f.low.push_back(kv.second.f("low"));
    f.close.push_back(kv.second.f("close")); f.volume.push_back(kv.second.f("volume"));
  }
  return f;
}

int main(int argc, char **argv) {
  if(argc < 3) { std::cerr << "usage: oca_cip_parity indicators|daily CANDLES.jsonl\n"; return 2; }
  std::string what = argv[1];
  cip::Frame f = load(argv[2]);
  if(what == "indicators") {
    cip::calculate_indicators(f, true);
    for(size_t i = 0; i < f.size(); i++) {
      std::cout << f.time[i];
      for(double v : {f.sma50[i], f.sma200[i], f.ema9[i], f.ema20[i], f.vwap[i], f.psar[i], (double)f.sar_trend[i],
                      f.macd[i], f.macd_signal[i], f.macd_hist[i], f.rsi14[i], f.adx14[i], f.plus_di[i], f.minus_di[i],
                      f.atr14[i]})
        std::cout << " " << py::repr(v);
      std::cout << "\n";
    }
  } else if(what == "daily") {
    cip::Daily d = cip::daily_bars(f);
    for(size_t i = 0; i < d.size(); i++)
      std::cout << clock::day_string(d.day[i]) << " " << py::repr(d.open[i]) << " " << py::repr(d.high[i]) << " "
                << py::repr(d.low[i]) << " " << py::repr(d.close[i]) << " " << py::repr(d.volume[i]) << " "
                << (int)d.bars[i] << "\n";
  } else if(what == "peak") {
    cip::Profile p = cip::build_profile(f);
    for(int k = 0; k < 168; k++)
      std::cout << k << " " << p.n[k] << " " << py::repr(p.quote_volume[k]) << " " << py::repr(p.range_pct[k]) << " "
                << py::repr(p.ret_pct[k]) << " " << py::repr(p.up_frac[k]) << " " << py::repr(p.vol_index[k]) << " "
                << py::repr(p.range_index[k]) << " " << py::repr(p.activity[k]) << "\n";
    for(auto &w : cip::peak_windows(p, 1.2))
      std::cout << "W " << w.start_how << " " << w.end_how << " " << w.hours << " " << w.start << "|" << w.end << " "
                << py::repr(w.activity) << " " << py::repr(w.ret_pct) << " " << py::repr(w.up_frac) << "\n";
  } else return 2;
  return 0;
}
