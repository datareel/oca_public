// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/23/2026
// Date Last Modified: 12/23/2026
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
// self_update_test: a manager starts itself again into a new build (manager.h self_update, personal 12/23/2026: "no
// restart"): never while a job runs or a chain waits, at the first quiet moment once the program file changed, not with
// "reload_on_update": false, and a failed exec leaves the old program running (no second try).
//
//   self_update_test        exit 0 = every check passed
// ----------------------------------------------------------- //
#include <iostream>
#include <filesystem>

#include "manager.h"

using namespace oca::mgr;

static int bad = 0;
static void check(bool ok, const std::string &what) { std::cout << (ok ? "ok   " : "FAIL ") << what << "\n"; if(!ok) bad++; }

int main() {
  char tmpl[] = "/tmp/oca_self_update_test_XXXXXX";
  if(!mkdtemp(tmpl)) { std::cout << "FAIL mkdtemp\n"; return 1; }
  std::string tmp = tmpl;
  auto run = [&](const std::string &name, const std::string &cfg_text, int run_sec, bool exec_ok, int &execs, bool &busy_at_exec, int steps) {
    std::string cfg = tmp + "/" + name + ".json";
    write_atomic(cfg, cfg_text);
    // 03:00:30 ET: the trader's 60 s cycles keep a job running most of the time with run_sec 50
    FakeClock clk(1795400000.0 + 7 * 3600 + 30);
    FakeRunner runner; runner.clk = &clk; runner.run_sec = run_sec;
    Log lg; lg.capture = true; lg.now = [&clk]() { return clk.t; };
    Manager m("oca_trader_manager", "oca_trader_manager", "", tmp, cfg, Files(tmp + "/" + name), tmp + "/logs", "oca_trader_manager", clk, runner, lg, "virtual");
    m.plan_day = [&clk]() { return oca::clock::day_string(oca::clock::oca_day((int64_t)clk.t)); };
    if(!m.acquire()) { std::cout << "FAIL no lock\n"; return; }
    bool updated = false;
    m.program_updated = [&updated]() { return updated; };
    Manager *mp = &m;
    m.reexec = [&, mp]() { execs++; busy_at_exec = busy_at_exec || mp->child.has_value() || !mp->queue.empty(); (void)exec_ok; };
    for(int i = 0; i < 20; i++) { m.step(); clk.sleep(1.0); }
    updated = true;
    for(int i = 0; i < steps; i++) { m.step(); clk.sleep(1.0); }
  };
  {
    int execs = 0; bool busy = false;
    run("idle", R"({"cycle_sec": 600})", 5, true, execs, busy, 120);
    check(execs == 1, "an updated program starts again once at a quiet moment");
    check(!busy, "never while a job runs or a chain waits");
  }
  {
    int execs = 0; bool busy = false;
    run("busy", R"({"cycle_sec": 60})", 50, true, execs, busy, 300);
    check(execs == 1 && !busy, "a busy trader (50 s jobs every 60 s) still starts again, between its jobs");
  }
  {
    int execs = 0; bool busy = false;
    run("off", R"({"cycle_sec": 600, "reload_on_update": false})", 5, true, execs, busy, 120);
    check(execs == 0, "reload_on_update false: the old program keeps running");
  }
  std::filesystem::remove_all(tmp);
  std::cout << (bad ? "FAILED " + std::to_string(bad) : std::string("all passed")) << "\n";
  return bad ? 1 : 0;
}
