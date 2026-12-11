// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/04/2026
// Date Last Modified: 12/04/2026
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
// supervise_test: the production CIP manager's supervisor (manager.h supervise; personal 12/04/2026 "fold the every-minute
// cron jobs into the managers"): automate/oca_supervise.sh starts once per wall-clock minute, never twice at once, not
// while stopping, next to the manager's own jobs; a manager without supervise_argv starts none; state.json lists it.
//
//   supervise_test        exit 0 = every check passed
// ----------------------------------------------------------- //
#include <iostream>

#include "manager.h"

using namespace oca::mgr;

static int bad = 0;
static void check(bool ok, const std::string &what) { std::cout << (ok ? "ok   " : "FAIL ") << what << "\n"; if(!ok) bad++; }

static int count(const FakeRunner &r, const std::string &job) {
  int n = 0;
  for(auto &s : r.started) if(s.second == job) n++;
  return n;
}

int main() {
  char tmpl[] = "/tmp/oca_supervise_test_XXXXXX";
  if(!mkdtemp(tmpl)) { std::cout << "FAIL mkdtemp\n"; return 1; }
  std::string tmp = tmpl;
  {
    FakeClock clk(1795400000.0);   // a whole minute (1795400000 / 60 = 29923333.33: starts 20 s into a minute)
    FakeRunner runner;
    runner.clk = &clk; runner.run_sec = 5;
    Log lg; lg.capture = true; lg.now = [&clk]() { return clk.t; };
    Files f(tmp + "/a/state");
    Manager m("oca_news_manager", "oca_news_manager", "", tmp, tmp + "/none.json", f, tmp + "/a/logs", "oca_news_manager", clk, runner, lg);
    m.supervise_argv = {tmp + "/oca_supervise.sh"};
    if(!m.acquire()) { std::cout << "FAIL no lock\n"; return 1; }
    for(int i = 0; i < 180; i++) { m.step(); clk.sleep(1.0); }
    int n = count(runner, "supervise");
    check(n == 3 || n == 4, "180 s: supervise started once a minute (" + std::to_string(n) + ")");
    std::set<int64_t> minutes;
    for(auto &s : runner.started) if(s.second == "supervise") minutes.insert((int64_t)std::floor(s.first / 60.0));
    check((int)minutes.size() == n, "never twice in the same wall-clock minute");
    std::string st = read_text(f.state);
    check(st.find("\"supervise\"") != std::string::npos, "state.json has the supervise entry");

    runner.run_sec = 150;   // a slow run: no second start while it runs
    int before = count(runner, "supervise");
    for(int i = 0; i < 120; i++) { m.step(); clk.sleep(1.0); }
    check(count(runner, "supervise") - before <= 1, "a running supervise is not started again");

    m.stopping = true;
    runner.run_sec = 1;
    before = count(runner, "supervise");
    for(int i = 0; i < 200; i++) { m.step(); clk.sleep(1.0); }
    check(count(runner, "supervise") == before, "stopping: no supervise started");
  }
  {
    FakeClock clk(1795400000.0);
    FakeRunner runner;
    runner.clk = &clk; runner.run_sec = 1;
    Log lg; lg.capture = true; lg.now = [&clk]() { return clk.t; };
    Files f(tmp + "/b/state");
    Manager m("oca_news_manager", "oca_news_manager", "", tmp, tmp + "/none.json", f, tmp + "/b/logs", "oca_news_manager", clk, runner, lg);
    if(!m.acquire()) { std::cout << "FAIL no lock\n"; return 1; }
    for(int i = 0; i < 180; i++) { m.step(); clk.sleep(1.0); }
    check(count(runner, "supervise") == 0, "no supervise_argv: nothing supervised");
    check(read_text(f.state).find("\"supervise\"") == std::string::npos, "no supervise_argv: no state entry");
  }
  std::string rm = "rm -rf '" + tmp + "'";
  if(system(rm.c_str()) != 0) {}
  std::cout << (bad ? "supervise test: " + std::to_string(bad) + " FAILED\n" : std::string("supervise test: all checks passed\n"));
  return bad ? 1 : 0;
}
