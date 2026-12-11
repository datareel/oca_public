// ----------------------------------------------------------- //
// C++ Source Code File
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
// live_safeguards_test: the 12/10/2026 live safeguards on a scratch folder, no network: the live switch (off by
// default, levels, the gate per mode), and the per-minute order throttle (order_throttle.h).
//
//   live_safeguards_test [--dir SCRATCH]
// ----------------------------------------------------------- //
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

#include "broker.h"           // py::Obj, which trade_settings.h uses
#include "order_throttle.h"
#include "trade_settings.h"

using namespace oca::trader;
namespace fs = std::filesystem;

static int bad = 0;
static void ck(bool ok, const std::string &what) {
  std::cout << (ok ? "ok   " : "FAIL ") << what << "\n";
  if(!ok) bad++;
}
static std::string refused(const std::string &mode, const std::string &core, const TradePaths *tp, bool = false) {
  try { check_mode(mode, core, tp); return ""; } catch(const TradeConfigError &e) { return e.what(); }
}

int main(int argc, char **argv) {
  std::string dir = argc > 2 && std::string(argv[1]) == "--dir" ? argv[2] : (fs::temp_directory_path() / "oca_live_safeguards_test").string();
  fs::remove_all(dir);
  fs::create_directories(dir);
  TradePaths tp{dir};
  unsetenv(TRADING_DISABLED_ENV);
  unsetenv(LIVE_ENV);

  // the switch: off by default, nothing but virtual / off without it
  ck(live_switch_level(tp) == 0, "the live switch is off when its file is missing");
  ck(refused("virtual", "", &tp, false).empty(), "virtual runs with the switch off");
  ck(refused("live_preview", "", &tp, false).find("live switch is off") != std::string::npos, "live_preview refused while the switch is off");
  ck(refused("live", "", &tp, false).find("live switch is off") != std::string::npos, "live refused while the switch is off");
  ck(refused("live", "", nullptr, false).find("no trading folder") != std::string::npos, "live refused with no trading folder");
  { std::ofstream(tp.live_switch_file()) << "not json"; }
  ck(live_switch_level(tp) == 0, "an unreadable switch file reads as off");

  live_switch_set(tp, 1, "test", 1000);
  ck(live_switch_level(tp) == 1, "preview set");
  ck(refused("live_preview", "", &tp, false).empty(), "live_preview runs at preview");
  ck(refused("live", "", &tp, false).find("needs live") != std::string::npos, "live refused at preview");

  live_switch_set(tp, 2, "test", 1001);
  ck(refused("live", "", &tp, false).find("OCA_COINBASE_LIVE") != std::string::npos, "live still needs OCA_COINBASE_LIVE=1");
  setenv(LIVE_ENV, "1", 1);
  ck(refused("live", "", &tp, false).empty(), "live runs at live with OCA_COINBASE_LIVE=1 on the production core");
  ck(refused("live", "claude_code_ai_trader", &tp, false).find("not the production core") != std::string::npos, "live refused for a dev core");
  live_switch_set(tp, 0, "test halt", 1002);
  ck(refused("live", "", &tp, false).find("live switch is off") != std::string::npos, "switch off again: live refused at once");
  std::ifstream log(tp.root() + "/live_switch.log");
  int lines = 0;
  for(std::string l; std::getline(log, l);) lines++;
  ck(lines == 3, "every change is in live_switch.log (3 lines)");

  // the throttle: N orders in 60 s, the next refused, an hour of history kept, then allowed again
  std::string md = dir + "/throttle";
  fs::create_directories(md);
  int ok = 0;
  for(int i = 0; i < 5; i++) if(order_throttle_take(md, 5, 5000 + i).empty()) ok++;
  ck(ok == 5, "5 orders in a minute pass at a limit of 5");
  ck(!order_throttle_take(md, 5, 5010).empty(), "the 6th order in the same minute is refused");
  ck(!order_throttle_take(md, 5, 5059).empty(), "still refused 59 s after the first");
  ck(order_throttle_take(md, 5, 5061).empty(), "allowed again once the first order is 61 s old");
  ck(!order_throttle_take(md, 0, 9000).empty(), "a limit of 0 sends nothing");
  TradeSettings s;
  ck(s.live_max_orders_per_minute == 10 && s.live_settings().live_max_orders_per_minute == 10, "live_max_orders_per_minute defaults to 10");
  bool ceiling = false;
  for(auto &c : live_ceilings()) if(std::string(c.key) == "live_max_orders_per_minute" && c.max == 30.0) ceiling = true;
  ck(ceiling, "live_max_orders_per_minute has a ceiling of 30");

  fs::remove_all(dir);
  std::cout << "live_safeguards_test: " << (bad ? std::to_string(bad) + " failed" : "all good") << "\n";
  return bad ? 1 : 0;
}
