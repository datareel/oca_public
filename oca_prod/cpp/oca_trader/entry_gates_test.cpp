// ----------------------------------------------------------- //
// C++ Source Code File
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
// entry_gates_test: the downtrend gate (entry_gates.h) on every window of a CANDLE JSONL file, one JSON line per
// window: {"end": i, "flag": null | {reason, price, vwap, ema20, sar}} (automate/tests/entry_gates_parity.py compares
// it with oca_public's entry_gates.downtrend).
//
//   entry_gates_test FILE WINDOW
// ----------------------------------------------------------- //
#include <iostream>
#include <map>

#include "bars.h"
#include "entry_gates.h"
#include "records.h"

using namespace oca;
using namespace oca::trader;

int main(int argc, char **argv) {
  if(argc < 3) { std::cerr << "usage: entry_gates_test FILE WINDOW\n"; return 2; }
  size_t w = (size_t)std::stoul(argv[2]);
  std::map<int64_t, py::Row> by;
  for(auto &r : bars::read_lines(argv[1])) by[records::parse_utc(r.s("start"))] = r;
  Bars all;
  for(auto &kv : by) {
    all.time.push_back(kv.first);
    all.open.push_back(kv.second.f("open")); all.high.push_back(kv.second.f("high")); all.low.push_back(kv.second.f("low"));
    all.close.push_back(kv.second.f("close")); all.volume.push_back(kv.second.f("volume"));
  }
  for(size_t end = std::min(w, all.size()); end <= all.size(); end++) {
    size_t from = end >= w ? end - w : 0;
    Bars b;
    for(size_t i = from; i < end; i++) {
      b.time.push_back(all.time[i]); b.open.push_back(all.open[i]); b.high.push_back(all.high[i]); b.low.push_back(all.low[i]);
      b.close.push_back(all.close[i]); b.volume.push_back(all.volume[i]);
    }
    GateFlag f;
    py::Obj o = py::Obj::new_dict();
    o.set("end", py::Obj::integer((long long)end));
    if(downtrend(&b, f)) {
      py::Obj x = py::Obj::new_dict();
      x.set("reason", py::Obj::str(f.reason)); x.set("price", py::Obj::number(f.price)); x.set("vwap", py::Obj::number(f.vwap));
      x.set("ema20", py::Obj::number(f.ema20)); x.set("sar", py::Obj::str(f.sar));
      o.set("flag", x);
    } else o.set("flag", py::Obj::none());
    std::string mc = market_character(&b);
    o.set("character", mc.empty() ? py::Obj::none() : py::Obj::str(mc));
    std::cout << o.dumps() << "\n";
  }
  return 0;
}
