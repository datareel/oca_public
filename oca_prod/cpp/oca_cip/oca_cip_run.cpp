// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/18/2026
// Date Last Modified: 11/20/2026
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
// oca_cip_run: one OCA CIP run in C++ (cip_run.h; oca_public's oca_cip pipeline, byte-equal data files).
//
//   oca_cip_run [--out DIR] [--replay DIR --now UNIX] [--no-book] [--source auto|coinbase|coingecko] [PRODUCT ...]
//
//   --out DIR      the CIP folder (default $OCA_DATA/screeners/cip)
//   --replay DIR   a recorded market instead of the live one (automate/tests/cip_run_parity.py), at --now
// Settings: the defaults, then $OCA_DATA/etc/oca_cip.json (cpp/oca_common/model_settings.h, read every run), then
// --source / --no-book when given.
// Exit 0 = the run wrote its files, 1 = nothing could be analyzed, 2 = bad arguments.
// ----------------------------------------------------------- //

#include <ctime>
#include <iostream>
#include <string>
#include <vector>

#include "cip_run.h"
#include "oca_env.h"

using namespace oca;

int main(int argc, char **argv) {
  std::string out, replay, source = "auto";
  int64_t now = (int64_t)time(nullptr);
  bool book = true, book_given = false, source_given = false;
  std::vector<std::string> products;
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--out") out = val();
    else if(a == "--replay") replay = val();
    else if(a == "--now") now = std::stoll(val());
    else if(a == "--no-book") { book = false; book_given = true; }
    else if(a == "--source") { source = val(); source_given = true; }
    else if(a.rfind("--", 0) == 0) { std::cerr << "oca_cip_run: unknown argument " << a << "\n"; return 2; }
    else {
      std::string p = providers::upper(a);
      if(p.find('-') == std::string::npos) p += "-USD";
      products.push_back(p);
    }
  }
  Env env = load_env();
  if(out.empty()) out = env.get("OCAscreeners", env.data + "/screeners") + "/cip";
  auto log = [](const std::string &m) { std::cerr << "oca_cip_run: " << m << "\n"; };
  // the defaults, then $OCA_DATA/etc/oca_cip.json (read every run: live changes, no restart), then the flags given
  cip::Settings st;
  model_settings::load(env.data, "oca_cip", cip::settings_fields(st), [&]() {
    if(book_given) st.book = book;
    if(source_given) st.source = source;
  }, log);
  try {
    std::unique_ptr<cip::MarketSource> src;
    std::unique_ptr<providers::MarketData> md;
    if(!replay.empty()) src.reset(new cip::ReplaySource(replay));
    else {
      md.reset(new providers::MarketData());
      src.reset(new cip::LiveSource(*md, env.get("OCAvar", env.var()), st.quotes, st.source, now));
    }
    cip::RunResult r = cip::run(products, st, out, *src, now, log);
    std::cout << "run " << r.stamp << ": " << r.universe << " in the universe, " << r.analyzed << " analyzed, " << r.failed.size()
              << " failed, " << r.daytrade.size() << " day trades -> " << out << "\n";
    return r.analyzed ? 0 : 1;
  } catch(const std::exception &e) {
    std::cerr << "oca_cip_run: " << e.what() << "\n";
    return 1;
  }
}
