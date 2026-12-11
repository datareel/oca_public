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
// oca_regression: the CIP regression (regression.h; oca_public's python3 -m oca_regression twin):
//
//   oca_regression fit cip|trader [--mode virtual] [--now UNIX]   fit and write $OCA_DATA/var/oca_regression/<model>/
//                                            corrections.json (+ history/); trader: the ledgers of trading/coinbase/<mode>
//   oca_regression show cip|trader [--now UNIX]   the current corrections' findings (none when older than 36 hours)
//   oca_regression backtest [--warmup 7]     the walk-forward check of the CIP fit
//
// Reads screeners/cip/validation/learning.jsonl and learning_blocks.jsonl (oca_cip_validate). It measures how the
// picks missed; nothing applies the corrections to a live list until personal turns them on.
// ----------------------------------------------------------- //
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "../oca_common/oca_args.h"
#include "oca_env.h"
#include "regression.h"
#include "trader_model.h"

using namespace oca;
using py::Obj;

static void print_findings(const Obj &doc) {
  if(const Obj *f = doc.get("findings"))
    for(auto &x : f->list) std::cout << "[" << x.get("severity")->text() << "] " << x.get("area")->text() << ": " << x.get("text")->text() << "\n";
}

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: oca_regression fit cip|trader [--mode M] | show cip|trader | backtest [--warmup N] [--now UNIX]\n"; return 2; }
  std::string cmd = argv[1], model = "cip", mode = "virtual";
  int warmup = 7;
  int64_t now = (int64_t)time(nullptr);
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    if(a == "--warmup" && i + 1 < argc) warmup = oca::args::to_int(argv[++i], a);
    else if(a == "--now" && i + 1 < argc) now = std::stoll(argv[++i]);
    else if(a == "--mode" && i + 1 < argc) mode = argv[++i];
    else if(a == "cip" || a == "trader") model = a;
    else { std::cerr << "oca_regression: unknown argument " << a << "\n"; return 2; }
  }
  Env env = load_env();
  std::string data = env.data;
  try {
    if(cmd == "fit") {
      Obj doc = model == "cip" ? regression::fit(data, now) : regression::trader_fit(data, mode, now);
      std::string path = regression::write(data, model, doc);
      print_findings(doc);
      std::cout << "written: " << path << "\n";
      return 0;
    }
    if(cmd == "show") {
      std::string path = regression::model_dir(data, model) + "/corrections.json";
      std::ifstream in(path);
      if(!in) { std::cout << "no corrections file yet\n"; return 1; }
      std::stringstream ss;
      ss << in.rdbuf();
      Obj doc;
      try { doc = py::loads(ss.str()); } catch(const std::exception &e) { std::cout << "unreadable corrections file: " << e.what() << "\n"; return 1; }
      if(doc.kind != Obj::DICT || !doc.get("schema") || doc.get("schema")->i != regression::SCHEMA || !doc.get("model") || doc.get("model")->text() != model) {
        std::cout << "corrections file of another schema or model\n";
        return 1;
      }
      std::string gen = doc.get("generated") ? doc.get("generated")->pystr() : "";
      int y, mo, d, h, mi, s, oh = 0, om = 0;
      char sign = '+';
      if(sscanf(gen.c_str(), "%d-%d-%dT%d:%d:%d%c%d:%d", &y, &mo, &d, &h, &mi, &s, &sign, &oh, &om) < 6) {
        std::cout << "corrections file without a time\n";
        return 1;
      }
      int64_t made = clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + s - (sign == '-' ? -1 : 1) * (oh * 3600 + om * 60);
      double age = (double)(now - made) / 3600;
      if(age > regression::MAX_AGE_HOURS) { std::cout << "corrections are " << py::f(age, 0) << " h old (over 36 h): not used\n"; return 1; }
      if(age < -1) { std::cout << "corrections file from the future (clock?)\n"; return 1; }
      print_findings(doc);
      return 0;
    }
    if(cmd == "backtest") {
      std::cout << regression::backtest(data, warmup).dumps(1) << "\n";
      return 0;
    }
    std::cerr << "oca_regression: unknown command " << cmd << "\n";
    return 2;
  } catch(const std::exception &e) {
    std::cerr << "oca_regression: " << e.what() << "\n";
    return 1;
  }
}
