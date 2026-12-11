// ----------------------------------------------------------- //
// C++ Source File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/24/2026
// Date Last Modified: 11/24/2026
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
// similar_test: similar.h's history and summaries as JSON lines, for automate/tests/similar_parity.py.
//   similar_test MODE_DIR TODAY LEARNING_FILE REGIME_HISTORY < setups.jsonl
// Each stdin line {"row": {...}, "regime": "winter", "hour": 10} prints {"n", "wins", "avg_net_pct"}; first the
// history, one {"source", "day", "product", "net_pct", <features>} line each.
// ----------------------------------------------------------- //
#include <iostream>
#include <string>

#include "similar.h"

using namespace oca;
using py::Obj;

static Obj feats(const trader::similar::Features &f) {
  Obj o = Obj::new_dict();
  for(const char *k : trader::similar::FEATURES) { auto it = f.find(k); o.set(k, it->second.empty() ? Obj::none() : Obj::str(it->second)); }
  return o;
}

int main(int argc, char **argv) {
  if(argc < 5) { std::cerr << "usage: similar_test MODE_DIR TODAY LEARNING_FILE REGIME_HISTORY < setups.jsonl\n"; return 2; }
  auto hist = trader::similar::history(argv[1], argv[2], argv[3], argv[4]);
  for(auto &h : hist) {
    Obj o = Obj::new_dict();
    o.set("source", Obj::str(h.source)); o.set("day", Obj::str(h.day)); o.set("product", Obj::str(h.product));
    o.set("net_pct", Obj::number(h.net_pct)); o.set("features", feats(h.f));
    std::cout << o.dumps() << "\n";
  }
  std::string line;
  while(std::getline(std::cin, line)) {
    if(line.empty()) continue;
    Obj q = py::loads(line);
    const Obj *rg = q.get("regime"), *hr = q.get("hour");
    auto s = trader::similar::summarize(trader::similar::features(*q.get("row"), rg && rg->kind == Obj::STR ? rg->s : "",
                                                                  hr && hr->kind == Obj::INT ? (int)hr->i : -1), hist);
    Obj o = Obj::new_dict();
    o.set("n", Obj::integer(s.n)); o.set("wins", Obj::integer(s.wins)); o.set("avg_net_pct", s.have_avg ? Obj::number(s.avg) : Obj::none());
    const Obj *fg = q.get("fear_greed"), *nw = q.get("news"), *row = q.get("row");
    o.set("conditions", trader::similar::conditions(rg && rg->kind == Obj::STR ? rg->s : "", fg && fg->kind == Obj::INT ? fg->i : -1,
                                                    trader::similar::text_of(row->get("Market_Character")), nw && nw->kind == Obj::INT ? (int)nw->i : 0, s));
    std::cout << o.dumps() << "\n";
  }
  return 0;
}
