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
// oca_patterns: the crypto pattern study (patterns.h; oca_public's python3 -m oca_patterns study twin):
//
//   oca_patterns study [--coins 40] [--days 30] [--no-feed] [--replay DIR --now UNIX]
//
// Detects the setups on the most traded Coinbase coins' hourly bars (through the bar cache), measures the outcomes,
// prints the summary, writes $OCA_DATA/var/oca_patterns/study.json and detections.jsonl, and (production, the primary
// writer) the Patterns DB feed var/oca_db/patterns/<day>.jsonl. --replay DIR reads DIR/products.jsonl and
// DIR/<PRODUCT>.jsonl (CANDLE rows) instead of the providers (tests).
// ----------------------------------------------------------- //
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "../oca_common/oca_args.h"
#include "bars.h"
#include "oca_env.h"
#include "patterns.h"
#include "providers.h"

using namespace oca;
using py::Obj;
namespace fs = std::filesystem;

int main(int argc, char **argv) {
  if(argc < 2 || std::string(argv[1]) != "study") { std::cerr << "usage: oca_patterns study [--coins 40] [--days 30] [--no-feed]\n"; return 2; }
  int coins = 40, days = 30;
  bool feed = true;
  std::string replay;
  int64_t now = (int64_t)time(nullptr);
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--coins") coins = oca::args::to_int(val(), a);
    else if(a == "--days") days = oca::args::to_int(val(), a);
    else if(a == "--no-feed") feed = false;
    else if(a == "--replay") replay = val();
    else if(a == "--now") now = std::stoll(val());
    else { std::cerr << "oca_patterns: unknown argument " << a << "\n"; return 2; }
  }
  Env env = load_env();
  std::string var = env.get("OCAvar", env.var());
  std::unique_ptr<providers::MarketData> md;
  std::unique_ptr<bars::BarStore> store;
  if(replay.empty()) { md.reset(new providers::MarketData()); store.reset(new bars::BarStore(*md, var)); store->now = [now]() { return now; }; }
  try {
    std::vector<py::Row> prods = replay.empty() ? md->products("USD", {"coinbase"}) : bars::read_lines(replay + "/products.jsonl");
    std::vector<std::string> pids;
    for(auto &r : prods) {
      if((int)pids.size() >= coins) break;
      const py::Value *td = r.get("trading_disabled");
      if(records::is_stablecoin(r.s("product_id")) || (td && td->kind == py::Value::BOOL && td->b)) continue;
      pids.push_back(r.s("product_id"));
    }
    if(std::find(pids.begin(), pids.end(), "BTC-USD") == pids.end()) pids.push_back("BTC-USD");
    int64_t end = now, start = now - (int64_t)days * 86400;
    std::vector<std::pair<std::string, patterns::Frame>> frames;
    for(auto &p : pids) {
      try {
        std::vector<py::Row> rows;
        if(replay.empty()) rows = store->candles(p, "ONE_HOUR", start, end);
        else for(auto &r : bars::read_lines(replay + "/" + p + ".jsonl")) { int64_t t = records::parse_utc(r.s("start")); if(start <= t && t < end) rows.push_back(r); }
        if(rows.empty()) throw std::runtime_error(p + " candles: no data");
        frames.push_back({p, patterns::to_frame(rows)});
      } catch(const std::exception &e) { std::cerr << "no bars for " << p << ": " << e.what() << "\n"; }
    }
    const patterns::Frame *btc = nullptr;
    for(auto &f : frames) if(f.first == "BTC-USD") btc = &f.second;
    std::vector<Obj> rows = patterns::collect(frames, btc);
    Obj summary = patterns::summarize(rows);
    std::string out = var + "/oca_patterns";
    fs::create_directories(out);
    { std::ofstream f(out + "/detections.jsonl"); for(auto &r : rows) f << r.dumps() << "\n"; }
    Obj doc = Obj::new_dict();
    doc.set("generated", Obj::str(records::utc_iso(end).substr(0, 19) + "+00:00")); doc.set("coins", Obj::integer((long long)frames.size()));
    doc.set("days", Obj::integer(days)); doc.set("summary", summary);
    { std::ofstream f(out + "/study.json"); f << doc.dumps(1); }
    for(auto &l : patterns::narrative(summary)) std::cout << l << "\n";
    if(feed) {
      size_t total = 0;
      for(auto &d : patterns::feed_objects(rows)) { std::string path; total += ocadb::feeds::append(var, "patterns", d.first, d.second, path); }
      std::cerr << "patterns feed: " << total << " new objects\n";
    }
    return 0;
  } catch(const std::exception &e) {
    std::cerr << "oca_patterns: " << e.what() << "\n";
    return 1;
  }
}
