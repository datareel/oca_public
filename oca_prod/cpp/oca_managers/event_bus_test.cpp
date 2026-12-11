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
// event_bus_test: the CIP manager's OSA event bus watch (manager.h event_bus, personal 12/08): the wake file's mtime at
// start runs nothing; a newer mtime runs event_wake once; a wake while a job runs waits for it; event_gap_sec spaces
// the runs; event_wake false (the default) and another manager kind never run it. OCA_OSA_BUS is a scratch folder.
//
//   event_bus_test        exit 0 = every check passed
// ----------------------------------------------------------- //
#include <iostream>
#include <filesystem>
#include <utime.h>

#include "manager.h"

using namespace oca::mgr;

static int bad = 0;
static void check(bool ok, const std::string &what) { std::cout << (ok ? "ok   " : "FAIL ") << what << "\n"; if(!ok) bad++; }

int main() {
  char tmpl[] = "/tmp/oca_event_bus_test_XXXXXX";
  if(!mkdtemp(tmpl)) { std::cout << "FAIL mkdtemp\n"; return 1; }
  std::string tmp = tmpl, bus = tmp + "/bus";
  make_dirs(bus);
  setenv("OCA_OSA_BUS", bus.c_str(), 1);
  auto wake = [&](double t) { write_atomic(bus + "/wake", "x\n"); struct utimbuf u{(time_t)t, (time_t)t}; utime((bus + "/wake").c_str(), &u); };
  wake(1795400000.0);
  auto count = [](FakeRunner &r) { int n = 0; for(auto &s : r.started) if(s.second == "event_wake") n++; return n; };

  auto make = [&](const std::string &kind, const std::string &cfg_text, FakeClock &clk, FakeRunner &runner, Log &lg, const std::string &name) {
    std::string cfg = tmp + "/" + name + ".json";
    write_atomic(cfg, cfg_text);
    return std::make_unique<Manager>(kind, kind, "claude_code_ai_trader", tmp, cfg, Files(tmp + "/" + name), tmp + "/logs", name, clk, runner, lg);
  };
  {
    // a clock between CIP slots (no scheduled job in the way): 03:07 ET
    FakeClock clk(1795400000.0 + 7 * 3600 + 7 * 60 + 13);
    FakeRunner runner; runner.clk = &clk; runner.run_sec = 20;
    Log lg; lg.capture = true; lg.now = [&clk]() { return clk.t; };
    auto m = make("oca_cip_manager", R"({"event_wake": true, "event_gap_sec": 60, "cadence_min": 1440, "follow_every_min": 1440, "daily": [], "tasks": []})", clk, runner, lg, "on");
    if(!m->acquire()) { std::cout << "FAIL no lock\n"; return 1; }
    for(int i = 0; i < 10; i++) { m->step(); clk.sleep(1.0); }
    check(count(runner) == 0, "the wake file's mtime at start runs nothing");
    wake(clk.t);
    for(int i = 0; i < 5; i++) { m->step(); clk.sleep(1.0); }
    check(count(runner) == 1, "a new wake runs event_wake once");
    wake(clk.t + 1);                                   // while the job runs (20 s) and inside the 60 s gap
    for(int i = 0; i < 30; i++) { m->step(); clk.sleep(1.0); }
    check(count(runner) == 1, "a wake during the job and the gap waits");
    for(int i = 0; i < 40; i++) { m->step(); clk.sleep(1.0); }
    check(count(runner) == 2, "after the gap the waiting wake runs once");
    for(int i = 0; i < 120; i++) { m->step(); clk.sleep(1.0); }
    check(count(runner) == 2, "no new wake: no more runs");
  }
  for(auto kc : std::vector<std::pair<std::string, std::string>>{{"oca_cip_manager", R"({"cadence_min": 1440, "follow_every_min": 1440, "daily": [], "tasks": []})"},
                                                                 {"oca_news_manager", R"({"event_wake": true})"}}) {
    FakeClock clk(1795400000.0 + 7 * 3600 + 7 * 60 + 13);
    FakeRunner runner; runner.clk = &clk; runner.run_sec = 5;
    Log lg; lg.capture = true; lg.now = [&clk]() { return clk.t; };
    auto m = make(kc.first, kc.second, clk, runner, lg, "off_" + kc.first);
    if(!m->acquire()) { std::cout << "FAIL no lock\n"; return 1; }
    for(int i = 0; i < 5; i++) { m->step(); clk.sleep(1.0); }
    wake(clk.t);
    for(int i = 0; i < 100; i++) { m->step(); clk.sleep(1.0); }
    check(count(runner) == 0, kc.first + (kc.first == "oca_cip_manager" ? " without event_wake" : " (not a CIP manager)") + ": no run");
  }
  std::filesystem::remove_all(tmp);
  std::cout << (bad ? "FAILED " + std::to_string(bad) : std::string("all passed")) << "\n";
  return bad ? 1 : 0;
}
