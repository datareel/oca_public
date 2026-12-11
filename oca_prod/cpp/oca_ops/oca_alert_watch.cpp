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
// oca_alert_watch: OCA's readiness and news database alerts (osa_prod's osa_premarket_ready.sh and osa_news_db_alert
// twins, made for a 24/7 market: checked every 15 minutes after the process check instead of before an open).
// ONE alert (email + short text + phone push, automate/oca_alert.sh) when a group goes down, one more if its problems
// change while down (at most every 30 minutes), and ONE "recovered" alert when it is clear again.
//
//   readiness   every FAIL line of the process check ($OCAproc/oca_process_check.json: a job with no good run for
//               too long, a manager with no heartbeat, the kill switch, an account under a quarter of its start, a
//               nearly full disk), or the process check itself not run for 45 minutes
//   news        the news writer: no good news run ($OCAproc/news.last) for 45 minutes (three 15 minute runs); the news
//               database: from 01:00 ET, yesterday's day (db/news/oodb/YYYY/MM/DD/commit.bin) not imported
//
//   oca_alert_watch [--alert] [--now UNIX] [--state FILE]
//     without --alert: print the state only; with it: send the alerts (recorded only when the sender returned 0,
//     so a failed send is tried again next run). OCA_ALERT_CMD names another sender (tests).
//   State $OCAproc/oca_alert_watch.json. Exit 0 all clear, 1 a group is down, 64 usage.
// ----------------------------------------------------------- //
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_common/oca_args.h"
#include "../oca_common/oca_clock.h"
#include "../oca_common/oca_main_guard.h"
#include "nlohmann/json.hpp"
#include "oca_env.h"

namespace fs = std::filesystem;
using json = nlohmann::json;

static std::string read_text(const std::string &p) { std::ifstream in(p); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }
static void write_atomic(const std::string &p, const std::string &t) {
  { std::ofstream f(p + ".tmp"); f << t; }
  fs::rename(p + ".tmp", p);
}
static std::string host() { char h[256] = {0}; gethostname(h, sizeof(h) - 1); std::string s = h; return s.substr(0, s.find('.')); }
static long long stamp_of(const std::string &p) { std::ifstream in(p); long long t = -1; if(!(in >> t)) return -1; return t; }

// the sender: SUBJECT as $1, BODY on stdin; its exit code
static int send(const std::string &repo, const std::string &subject, const std::string &body) {
  std::string cmd = getenv("OCA_ALERT_CMD") ? getenv("OCA_ALERT_CMD") : repo + "/automate/oca_alert.sh";
  int fds[2];
  if(pipe(fds) != 0) return 1;
  pid_t p = fork();
  if(p < 0) { close(fds[0]); close(fds[1]); return 1; }
  if(p == 0) {
    dup2(fds[0], 0);
    for(int fd = 3; fd < 1024; fd++) close(fd);
    execl("/usr/bin/timeout", "timeout", "400", cmd.c_str(), subject.c_str(), (char *)nullptr);
    _exit(127);
  }
  close(fds[0]);
  if(write(fds[1], body.data(), body.size()) < 0) {}
  close(fds[1]);
  int st = 0;
  waitpid(p, &st, 0);
  return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
}

int main(int argc, char **argv) {
  bool alert = false;
  long long now = (long long)time(nullptr);
  std::string state_path;
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if(a == "--alert") alert = true;
    else if(a == "--now" && i + 1 < argc) now = (long long)oca::args::to_num(argv[++i], a);
    else if(a == "--state" && i + 1 < argc) state_path = argv[++i];
    else { std::cerr << "usage: oca_alert_watch [--alert] [--now UNIX] [--state FILE]\n"; return 64; }
  }
  oca::Env env = oca::load_env();
  std::string proc = env.get("OCAproc", env.proc()), db = env.get("OCAdb", env.db());
  if(state_path.empty()) state_path = proc + "/oca_alert_watch.json";
  std::string repo = env.home;
  if(repo.empty()) {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    std::string exe = n > 0 ? std::string(buf, (size_t)n) : "";
    repo = fs::path(exe).parent_path().parent_path().parent_path().string();   // <repo>/cpp/bin/X
  }

  // ---- the problems of each group ----
  std::vector<std::string> ready, news;
  {
    std::string pc = proc + "/oca_process_check.json";
    struct stat sb;
    if(stat(pc.c_str(), &sb) != 0) ready.push_back("process check: never run (no " + pc + ")");
    else {
      if(now - (long long)sb.st_mtime > 45 * 60)
        ready.push_back("process check: not run for " + std::to_string((now - (long long)sb.st_mtime) / 60) + " minutes");
      try {
        json d = json::parse(read_text(pc));
        for(auto &c : d.value("checks", json::array()))
          if(c.value("level", "") == "FAIL") ready.push_back(c.value("area", "?") + ": " + c.value("text", ""));
      } catch(...) { ready.push_back("process check: unreadable (" + pc + ")"); }
    }
  }
  {
    long long t = stamp_of(proc + "/news.last");
    if(t < 0) news.push_back("news writer: no good news run yet");
    else if(now - t > 45 * 60) news.push_back("news writer: last good news run " + std::to_string((now - t) / 60) + " minutes ago");
    oca::clock::Local l = oca::clock::to_et(now);
    if(l.minute_of_day() >= 60) {
      int y; unsigned m, d;
      oca::clock::civil_from_days(l.days - 1, y, m, d);
      char rel[32];
      snprintf(rel, sizeof(rel), "%04d/%02u/%02u", y, m, d);
      std::string dayp = db + "/news/oodb/" + rel + "/commit.bin";
      if(!fs::exists(dayp)) news.push_back("news database: yesterday's day " + oca::clock::day_string(l.days - 1) + " was not imported (no " + dayp + ")");
    }
  }

  // ---- the transitions ----
  json st;
  try { st = json::parse(read_text(state_path)); } catch(...) { st = json::object(); }
  if(!st.is_object()) st = json::object();
  bool any_down = false;
  struct G { const char *key, *title; std::vector<std::string> *probs; };
  for(G g : {G{"readiness", "not ready", &ready}, G{"news", "news database down", &news}}) {
    json &s = st[g.key];
    if(!s.is_object()) s = json{{"down", false}};
    bool was = s.value("down", false), down = !g.probs->empty();
    json probs = *g.probs, keys = json::array();      // keys: each problem's area (the text before ':'), so a
    for(auto &p : *g.probs) keys.push_back(p.substr(0, p.find(':')));   // growing age is no new problem
    std::cout << g.key << ": " << (down ? "DOWN" : "ok");
    for(auto &p : *g.probs) std::cout << "\n  " << p;
    std::cout << "\n";
    any_down = any_down || down;
    std::string subject, body;
    if(down && (!was || (keys != s.value("keys", json::array()) && now - s.value("alerted", 0LL) >= 1800))) {
      subject = std::string("OCA PROD ") + g.title + " on " + host();
      for(auto &p : *g.probs) body += p + "\n";
      body += "\nData root: " + env.data + "\nOne alert per change (at most every 30 minutes); a recovered message follows.\n";
    } else if(!down && was) {
      subject = std::string("OCA PROD ") + g.key + " recovered on " + host();
      body = std::string(g.key) + " is clear again (down since " + oca::clock::stamp(s.value("since", now)) + ").\n";
    } else {
      if(down) s["problems_now"] = probs;
      continue;
    }
    if(!alert) continue;
    int rc = send(repo, subject, body);
    std::cout << "alert: " << subject << " (sender rc " << rc << ")\n";
    if(rc != 0) continue;                       // not recorded: tried again next run
    if(down) { if(!was) s["since"] = now; s["down"] = true; s["problems"] = probs; s["keys"] = keys; s["alerted"] = now; }
    else s = json{{"down", false}, {"recovered", now}};
  }
  fs::create_directories(fs::path(state_path).parent_path());
  write_atomic(state_path, st.dump(1));
  return any_down ? 1 : 0;
}
