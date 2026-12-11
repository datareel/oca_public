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
// oca_loss_review: the daily loss review of both books (loss_review.h; oca_public's python -m oca_trader.loss_review
// twin). Writes trading/coinbase/<book>/losses/<day>.jsonl and <day>.md (internal only).
//
//   oca_loss_review [--day YYYY-MM-DD] [--mode virtual] [--force] [--replay DIR --now UNIX]
//
// --replay DIR: bars/<PRODUCT>_<GRANULARITY>.jsonl CANDLE rows (FIVE_MINUTE, ONE_HOUR), filtered to [start, end) as the
// bar store would answer; no network. Live: the bar store ($OCAvar/oca_market, the providers).
// ----------------------------------------------------------- //
#include <ctime>
#include <iostream>
#include <string>

#include "bars.h"
#include "loss_review.h"
#include "oca_env.h"
#include "providers.h"

using namespace oca;

int main(int argc, char **argv) {
  std::string day, mode = "virtual", replay;
  bool force = false;
  int64_t now = 0;
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() { if(i + 1 >= argc) { std::cerr << "oca_loss_review: " << a << " needs a value\n"; exit(64); } return std::string(argv[++i]); };
    if(a == "--day") day = val();
    else if(a == "--mode") mode = val();
    else if(a == "--force") force = true;
    else if(a == "--replay") replay = val();
    else if(a == "--now") now = std::stoll(val());
    else { std::cerr << "oca_loss_review: unknown argument " << a << "\n"; return 64; }
  }
  if(!now) now = (int64_t)time(nullptr);
  if(day.empty()) day = clock::day_string(clock::oca_day(now));
  Env env = load_env();
  loss::Env le{env.get("OCAtrading", env.data + "/trading"), env.get("OCAvar", env.var())};
  loss::BarsFn bars;
  std::unique_ptr<providers::MarketData> md;
  std::unique_ptr<bars::BarStore> store;
  if(!replay.empty()) {
    bars = [replay](const std::string &p, const std::string &g, int64_t s, int64_t e) {
      std::vector<py::Row> out;
      std::string f = replay + "/bars/" + p + "_" + g + ".jsonl";
      if(!std::filesystem::exists(f)) throw std::runtime_error(p + " " + g + ": no data");
      for(auto &r : bars::read_lines(f)) { int64_t t = records::parse_utc(r.s("start")); if(t >= s && t < e) out.push_back(r); }
      return out;
    };
  } else {
    md.reset(new providers::MarketData());
    store.reset(new bars::BarStore(*md, le.var_dir));
    bars::BarStore *st = store.get();
    st->now = [now]() { return now; };
    bars = [st](const std::string &p, const std::string &g, int64_t s, int64_t e) { return st->candles(p, g, s, e); };
  }
  try {
    auto recs = loss::review(day, mode, le, bars, now, force);
    loss::Summary s = loss::summary(recs);
    std::string cs;
    for(size_t i = 0; i < s.causes.size(); i++) cs += (i ? ", " : "") + s.causes[i].first + " " + std::to_string(s.causes[i].second);
    std::cout << day << ": " << s.losses << " losses, net " << s.net.pystr() << "; " << (cs.empty() ? "no losses" : cs) << "\n";
    return 0;
  } catch(const std::exception &e) {
    std::cerr << "oca_loss_review: " << e.what() << "\n";
    return 1;
  }
}
