// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/23/2026
// Date Last Modified: 11/23/2026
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
// manager_alert_test: the managers' phone alerts (manager.h job_alerts / alert_due / push_alert, osa_prod mgr_core
// alert_trouble's twin): a job failing 3 times in a row alerts once, then not again for 30 minutes, then again; a
// recovery sends one push; rc 2 is not a failure; the push runs with none of the manager's open files (a held lock
// stays the manager's) and does not wait for the sender. Nothing is sent: OCA_ALERT_CMD is a scratch script.
//
//   manager_alert_test        exit 0 = every check passed
// ----------------------------------------------------------- //
#include <iostream>

#include "manager.h"

using namespace oca::mgr;

static int bad = 0;
static void check(bool ok, const std::string &what) { std::cout << (ok ? "ok   " : "FAIL ") << what << "\n"; if(!ok) bad++; }

int main() {
  char tmpl[] = "/tmp/oca_mgr_alert_test_XXXXXX";
  if(!mkdtemp(tmpl)) { std::cout << "FAIL mkdtemp\n"; return 1; }
  std::string tmp = tmpl;
  FakeClock clk(1795400000.0);
  FakeRunner runner;
  runner.clk = &clk; runner.run_sec = 1;
  std::map<std::string, int> rcs;
  runner.rc_of = [&rcs](const std::string &j) { return rcs.count(j) ? rcs[j] : 0; };
  Log lg;
  lg.capture = true;
  lg.now = [&clk]() { return clk.t; };
  Files f(tmp + "/state");
  std::vector<std::string> sent;
  Manager m("oca_news_manager", "oca_news_manager", "", tmp, tmp + "/none.json", f, tmp + "/logs", "oca_news_manager", clk, runner, lg);
  m.label = "oca_news_manager";
  m.alert = [&sent](const std::string &t) { sent.push_back(t); };
  if(!m.acquire()) { std::cout << "FAIL no lock\n"; return 1; }
  auto run = [&](const std::string &job, int rc) {
    rcs[job] = rc;
    m.queue.push_back({job, clk.t, "by hand"});
    for(int i = 0; i < 5; i++) { m.step(); clk.sleep(1.0); }
  };

  run("check", 1); run("check", 3);
  check(sent.empty(), "2 failures in a row: no alert");
  run("check", 3);
  check(sent.size() == 1 && sent[0].find("check failed 3 times in a row (last rc 3)") != std::string::npos, "3rd failure in a row: one alert");
  run("check", 3); run("check", 1);
  check(sent.size() == 1, "more failures within 30 min: no second alert");
  clk.t += ALERT_QUIET_SEC + 1;
  run("check", 3);
  check(sent.size() == 2, "still failing after 30 min: alerts again");
  run("check", 0);
  check(sent.size() == 3 && sent[2].find("check ok again after 6 failed runs") != std::string::npos, "recovery: one push");
  run("check", 0);
  check(sent.size() == 3, "ok runs after that: nothing");
  run("news", 2); run("news", 2); run("news", 2);
  check(sent.size() == 3, "rc 2 (nothing to do) is not a failure");
  run("news", 5); run("check", 5); run("news", 5); run("check", 5);
  check(sent.size() == 3, "failures of two jobs counted apart");
  run("news", 5);
  check(sent.size() == 4 && sent[3].find("news failed 3") != std::string::npos, "the other job's 3rd failure alerts");
  m.alert = nullptr;
  for(int i = 0; i < 4; i++) run("patterns", 1);
  check(sent.size() == 4, "no alert function (candidate core, plan): nothing sent");

  // push_alert: the sender gets the text, the manager's held lock is not inherited, and it does not wait
  std::string out = tmp + "/pushed.txt", sender = tmp + "/sender.sh", lockp = tmp + "/held.lock";
  { std::ofstream s(sender); s << "#!/bin/sh\n{ echo \"subject $1\"; cat; } > '" << out << "'\nsleep 3\n"; }
  chmod(sender.c_str(), 0755);
  setenv("OCA_ALERT_CMD", sender.c_str(), 1);
  int lk = ::open(lockp.c_str(), O_RDWR | O_CREAT, 0644);     // no O_CLOEXEC: the worst case
  flock(lk, LOCK_EX);
  double t0 = wall_now();
  push_alert(tmp, "OCA test alert", "OCA test subject");
  check(wall_now() - t0 < 2, "push_alert returns at once (the sender sleeps 3 s)");
  ::close(lk);
  usleep(500000);
  int lk2 = ::open(lockp.c_str(), O_RDWR);
  check(flock(lk2, LOCK_EX | LOCK_NB) == 0, "the manager's lock is free once it closes it (the sender holds no copy)");
  ::close(lk2);
  for(int i = 0; i < 20 && read_text(out).empty(); i++) usleep(100000);
  check(read_text(out) == "subject OCA test subject\nOCA test alert\n", "the sender got the subject and the alert text on stdin");
  std::string rm = "rm -rf '" + tmp + "'";
  if(system(rm.c_str()) != 0) {}
  std::cout << "manager alert test: " << (bad ? "FAILED" : "all checks passed") << "\n";
  return bad ? 1 : 0;
}
