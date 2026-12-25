// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/19/2026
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
// The command line of the OCA process managers (manager.h), built four times: oca_cip_manager, oca_trader_manager,
// oca_hold_manager and oca_news_manager (OCA_MANAGER_NAME); oca_public's python -m oca_managers.manager commands:
//
//   X [--core NAME] [--model tam|fam] [--api coinbase --mode virtual|paper] ensure          (cron, every minute: start it unless it runs, restart a hung one;
//                                                       a manager stopped by hand stays stopped until `start`)
//   X ... start [--foreground] | stop [--wait S] | status [--json] | reload | pause | resume | run JOB
//   X ... plan [--from UNIX] [--hours H] [--run-sec S] (the schedule on a fake clock: what would start when)
//
// --core NAME runs on that core's root from the core registry (dev cores: the trader stays virtual, oca_run.sh and
// oca_trader refuse paper / live for them). The hold manager needs --model.
// ----------------------------------------------------------- //
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cstdio>
#include <fstream>
#include <memory>
#include <iostream>
#include <string>
#include <vector>

#include "../oca_common/oca_args.h"
#include "../oca_common/oca_main_guard.h"
#include "manager.h"
#include "oca_env.h"
#include "registry.h"

#ifndef OCA_MANAGER_NAME
#define OCA_MANAGER_NAME "oca_cip_manager"
#endif

using namespace oca;
using namespace oca::mgr;

static volatile sig_atomic_t g_term = 0;
static void on_term(int) { g_term = 1; }

static int usage(const std::string &name) {
  std::cerr << "usage: " << name << " [--core NAME]" << (name == "oca_hold_manager" ? " --model tam|fam" : name == "oca_trader_manager" ? " [--api coinbase] [--mode virtual|paper]" : "")
            << " ensure | start [--foreground] | stop [--wait S] | status [--json] | reload | pause | resume | run JOB | "
               "plan [--from UNIX] [--hours H] [--run-sec S]\n";
  return 64;
}

// the current plan's Trading_Day (screeners/cip/reports/cip_daytrade_top10.csv, first row), '' without one
static std::string plan_day_of(const std::string &screeners) {
  std::ifstream in(screeners + "/cip/reports/cip_daytrade_top10.csv");
  std::string head, row;
  if(!std::getline(in, head) || !std::getline(in, row)) return "";
  auto split = [](const std::string &l) {
    std::vector<std::string> out; std::string cur; bool q = false;
    for(size_t i = 0; i < l.size(); i++) {
      char c = l[i];
      if(q) { if(c == '"') { if(i + 1 < l.size() && l[i + 1] == '"') { cur += '"'; i++; } else q = false; } else cur += c; }
      else if(c == '"') q = true; else if(c == ',') { out.push_back(cur); cur.clear(); } else if(c != '\r') cur += c;
    }
    out.push_back(cur);
    return out;
  };
  auto h = split(head), r = split(row);
  for(size_t i = 0; i < h.size(); i++) if(h[i] == "Trading_Day") return i < r.size() ? r[i].substr(0, 10) : "";
  return "";
}

int main(int argc, char **argv) {
  std::string base = OCA_MANAGER_NAME, model, core, cmd, job, api = "coinbase", mode = "virtual";
  bool foreground = false, as_json = false;
  double wait_sec = 0, from = 0, hours = 24, run_sec = 30;
  std::vector<std::string> pos;
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--core") core = val();
    else if(a == "--model") model = val();
    else if(a == "--api") api = val();
    else if(a == "--mode") mode = val();
    else if(a == "--foreground") foreground = true;
    else if(a == "--json") as_json = true;
    else if(a == "--wait") wait_sec = oca::args::to_num(val(), a);
    else if(a == "--from") from = oca::args::to_num(val(), a);
    else if(a == "--hours") hours = oca::args::to_num(val(), a);
    else if(a == "--run-sec") run_sec = oca::args::to_num(val(), a);
    else if(a.rfind("--", 0) == 0) return usage(base);
    else pos.push_back(a);
  }
  if(pos.empty()) return usage(base);
  cmd = pos[0];
  if(cmd == "run") { if(pos.size() < 2 || !known_job(pos[1])) { std::cerr << base << ": run needs a job\n"; return 64; } job = pos[1]; }
  if(base == "oca_hold_manager" && model != "tam" && model != "fam") return usage(base);
  if(base != "oca_hold_manager" && !model.empty()) return usage(base);
  if(base == "oca_trader_manager" && mode != "virtual" && mode != "paper" && mode != "live_preview") {
    std::cerr << base << ": refused: mode " << mode << " (virtual; paper or live_preview for the production core; live is refused in this version)\n";
    return 64;
  }
  std::string name = base == "oca_hold_manager" ? base + "/" + model : base == "oca_trader_manager" ? base + "/" + api + "/" + mode : base;
  std::string kind = base == "oca_hold_manager" ? name : base;

  // the core: its root and variables from the registry (none for the production core)
  if(core.empty() && getenv("OCA_CORE")) core = getenv("OCA_CORE");
  try {
    if(!core.empty()) {
      auto ev = cores::env_for(core);
      if(ev.empty()) core = "";
      for(auto &kv : ev) setenv(kv.first.c_str(), kv.second.c_str(), 1);
    }
    if(base == "oca_trader_manager" && (mode == "paper" || mode == "live_preview") && !cores::is_production_core(core)) {
      std::cerr << base << ": refused: " << mode << " is the production core's (core " << core << " trades virtual only)\n";
      return 64;
    }
  } catch(const std::exception &e) {
    std::cerr << base << ": core " << core << ": " << e.what() << "\n";
    return 64;
  }
  Env env = load_env();
  std::string var = env.get("OCAvar", env.var()), etc = env.get("OCAetc", env.etc()), logs = env.get("OCAlogs", env.logs());
  std::string screeners = env.get("OCAscreeners", env.data + "/screeners");
  // the trader units other than virtual have their own config (etc/oca_trader_manager/<api>/<mode>.json), so the virtual
  // unit's etc/oca_trader_manager.json (oca_public's name) never has to name their mode
  std::string config_path = base == "oca_hold_manager" ? etc + "/oca_hold_manager/" + model + ".json"
                          : base == "oca_trader_manager" && mode != "virtual" ? etc + "/oca_trader_manager/" + api + "/" + mode + ".json"
                          : etc + "/" + base + ".json";
  std::string repo = env.home;
  if(repo.empty()) {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    std::string exe = n > 0 ? std::string(buf, (size_t)n) : "";
    repo = dir_of(dir_of(dir_of(exe)));   // <repo>/cpp/bin/X
  }
  Files files(var + "/" + name);
  std::string label = name + (core.empty() ? "" : " (core " + core + ")");
  // alerts only for the production core (a candidate core sends none)
  bool production = false;
  try { production = cores::is_production_core(core); } catch(...) { production = false; }
  auto make = [&](Clock &clk, Runner &rn, Log &lg, const Files &f, const std::string &logs_dir) {
    auto m = std::make_unique<Manager>(name, kind, core, repo, config_path, f, logs_dir, base, clk, rn, lg, base == "oca_trader_manager" ? mode : "");
    m->plan_day = [screeners]() { return plan_day_of(screeners); };
    m->label = label;
    if(production) m->alert = [repo](const std::string &t) { push_alert(repo, t); };
    // the production CIP manager keeps the other managers running (the managers list, automate/oca_supervise.sh);
    // etc/oca_supervise.off turns that off: the script reads it every minute (12/23: no restart; before, only at start)
    if(base == "oca_cip_manager" && core.empty())
      m->supervise_argv = {repo + "/automate/oca_supervise.sh"};
    if(!core.empty()) m->child_env["OCA_CORE"] = core;
    if(base == "oca_trader_manager") { m->child_env["OCA_TRADER_MODE"] = mode; m->child_env["OCA_TRADER_API"] = api; }
    return m;
  };

  if(cmd == "plan") {
    // the schedule on a fake clock: a scratch state folder, children of --run-sec seconds
    char tmpl[] = "/tmp/oca_manager_plan_XXXXXX";
    std::string tmp = mkdtemp(tmpl) ? tmpl : "/tmp/oca_manager_plan";
    FakeClock clk(from > 0 ? from : wall_now());
    FakeRunner runner;
    runner.clk = &clk; runner.run_sec = run_sec;
    Log lg;
    lg.capture = true;
    lg.now = [&clk]() { return clk.t; };
    try {
      auto m = make(clk, runner, lg, Files(tmp + "/state"), tmp + "/logs");
      m->plan_day = [&clk]() { return clock::day_string(clock::oca_day((int64_t)clk.t)); };   // a plan for every day
      m->alert = nullptr;                                                                   // the plan sends nothing
      m->supervise_argv.clear();                                                            // and starts no ensures
      if(!m->acquire()) { std::cerr << "plan: no lock\n"; return 1; }
      double end = clk.t + hours * 3600;
      while(clk.t < end) { m->step(); clk.sleep(1.0); }
    } catch(const std::exception &e) { std::cerr << base << ": " << e.what() << "\n"; return 1; }
    for(auto &st : runner.started) std::cout << fmt_et(st.first, "date") << " " << fmt_et(st.first, "time") << " " << st.second << "\n";
    for(auto &l : lg.captured) if(l.find("WARNING") != std::string::npos || l.find("ERROR") != std::string::npos) std::cout << l << "\n";
    std::string rm = "rm -rf '" + tmp + "'";
    if(system(rm.c_str()) != 0) {}
    return 0;
  }

  if(cmd == "status") {
    long pid = lock_pid(files.lock);
    json st;
    try { st = json::parse(read_text(files.state)); } catch(...) { st = json::object(); }
    auto hb = mtime(files.heartbeat);
    if(as_json) {
      json o{{"running", pid != 0}, {"supervisor", pid ? json(pid) : json(nullptr)}, {"stopped_by_hand", exists(files.stopped)}};
      for(auto &kv : st.items()) o[kv.key()] = kv.value();
      std::cout << o.dump(1) << "\n";
      return 0;
    }
    std::cout << label << ": " << (pid ? "running (pid " + std::to_string(pid) + ")" : std::string("not running") + (exists(files.stopped) ? " (stopped by hand; `start` starts it)" : ""))
              << ", heartbeat " << (hb ? std::to_string((long)(wall_now() - *hb)) + "s ago" : std::string("none")) << ", paused " << (st.value("paused", false) ? "True" : "False") << "\n";
    if(st.contains("child") && st["child"].is_object()) std::cout << "  child: " << st["child"]["job"].get<std::string>() << " pid " << st["child"]["pid"].dump() << "\n";
    if(st.contains("last_run") && st["last_run"].is_object())
      std::cout << "  last:  " << st["last_run"]["job"].get<std::string>() << " at " << fmt_et(st["last_run"]["start"].get<double>(), "time") << " rc " << st["last_run"]["rc"].dump() << "\n";
    if(st.contains("next")) for(auto &n : st["next"]) std::cout << "  next:  " << n["job"].get<std::string>() << " at " << fmt_et(n["at"].get<double>(), "time") << "\n";
    if(pid && hb && wall_now() - *hb > HANG_SEC) std::cout << "WARNING: no heartbeat for " << (long)(wall_now() - *hb) << " s (ensure restarts a hung manager)\n";
    return 0;
  }

  if(cmd == "stop" || cmd == "pause" || cmd == "resume" || cmd == "reload" || cmd == "run") {
    long pid = lock_pid(files.lock);
    if(cmd == "stop" && !pid) { std::cout << "not running\n"; return 0; }
    json c{{"cmd", cmd}};
    if(cmd == "run") c["job"] = job;
    send(files, c);
    if(cmd != "stop") { std::cout << "sent " << cmd << "\n"; return 0; }
    double until = wall_now() + wait_sec;
    while(wall_now() < until && lock_pid(files.lock)) usleep(250000);
    std::cout << (lock_pid(files.lock) ? "stopping (pid " + std::to_string(pid) + ")" : std::string("stopped")) << "\n";
    return 0;
  }

  if(cmd != "start" && cmd != "ensure") return usage(base);
  long pid = lock_pid(files.lock);
  if(cmd == "ensure") {
    if(!pid && exists(files.stopped)) return 0;          // stopped by hand: stays stopped until `start`
    if(pid) {
      auto hb = mtime(files.heartbeat);
      if(!hb || wall_now() - *hb <= HANG_SEC * 2 || pid < 0) return 0;
      long age = (long)(wall_now() - *hb);
      std::cout << "hung (heartbeat " << age << "s): restarting\n";
      kill((pid_t)pid, SIGKILL);
      for(int i = 0; i < 20 && lock_pid(files.lock); i++) usleep(250000);
      std::string why = "the manager was hung (no heartbeat for " + std::to_string(age) + " s): killed and restarted";
      if(production && alert_due(files, "hung", why, wall_now()))
        push_alert(repo, "OCA " + short_host() + " " + label + ": " + why);
    } else {
      // not running and not stopped by hand: a crash (or the boot). Two starts within 10 minutes send an alert.
      double now = wall_now();
      json st;
      try { st = json::parse(read_text(files.root + "/ensure_starts.json")); } catch(...) { st = json::array(); }
      json keep = json::array();
      if(st.is_array()) for(auto &t : st) if(t.is_number() && t.get<double>() > now - 600) keep.push_back(t);
      keep.push_back(now);
      make_dirs(files.root);
      write_atomic(files.root + "/ensure_starts.json", keep.dump());
      std::string why = "the manager was not running (not stopped by hand) " + std::to_string(keep.size()) + " times in 10 min: started it again";
      if(keep.size() >= 2 && production && alert_due(files, "restarts", why, now))
        push_alert(repo, "OCA " + short_host() + " " + label + ": " + why);
    }
  } else if(pid) {
    std::cout << "already running (supervisor " << pid << ")\n";
    return 3;
  }
  try { load_config(kind, config_path, base == "oca_trader_manager" ? mode : ""); }
  catch(const std::exception &e) { std::cerr << label << ": " << e.what() << "\n"; return 64; }
  if(!foreground) {
    pid_t p = fork();
    if(p < 0) { perror("fork"); return 1; }
    if(p > 0) { std::cout << "started " << name << "\n"; return 0; }
    setsid();
    int nul = open("/dev/null", O_RDWR);
    if(nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
    // the manager itself keeps only the job environment (review 12/04): a manager started from a login shell or an
    // agent session held that session's tokens for its whole life (and handed them to its alert senders)
    scrub_job_env();
  }
  signal(SIGTERM, on_term);
  signal(SIGINT, on_term);
  signal(SIGHUP, SIG_IGN);
  // nice 10 (not +10: a manager the supervisor starts already runs at the CIP manager's 10 and must not drop to 19)
  if(getpriority(PRIO_PROCESS, 0) < 10 && setpriority(PRIO_PROCESS, 0, 10) != 0) {}
  RealClock clk;
  RealRunner runner;
  Log lg;
  lg.path = logs + "/" + base + ".log";
  lg.console = foreground && !getenv("OCA_MGR_REEXEC");
  // the program file at the start: a new build renamed over it later is a new inode (manager.h self_update)
  std::string self_exe;
  struct stat self_st{};
  {
    char buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if(n > 0) self_exe = std::string(buf, (size_t)n);
    if(self_exe.size() > 10 && self_exe.compare(self_exe.size() - 10, 10, " (deleted)") == 0) self_exe.clear();
    if(!self_exe.empty() && stat("/proc/self/exe", &self_st) != 0) self_exe.clear();
  }
  try {
    auto m = make(clk, runner, lg, files, logs);
    if(!m->acquire()) { lg.warning(label + ": another manager holds the lock"); return 3; }
    // a start into a new build: the pause it had (OCA_MGR_PAUSED, set by reexec below) carries over
    if(const char *pz = getenv("OCA_MGR_PAUSED")) { m->paused = true; m->reason = pz; }
    unsetenv("OCA_MGR_PAUSED");
    unsetenv("OCA_MGR_REEXEC");
    if(!self_exe.empty()) {
      auto seen = std::make_shared<std::pair<dev_t, ino_t>>(self_st.st_dev, self_st.st_ino);
      dev_t dev0 = self_st.st_dev; ino_t ino0 = self_st.st_ino;
      m->program_updated = [self_exe, dev0, ino0, seen]() {
        struct stat sb;
        if(stat(self_exe.c_str(), &sb) != 0 || !S_ISREG(sb.st_mode) || access(self_exe.c_str(), X_OK) != 0) return false;
        if(sb.st_dev == dev0 && sb.st_ino == ino0) return false;
        bool steady = seen->first == sb.st_dev && seen->second == sb.st_ino;    // the same new file on two checks
        *seen = {sb.st_dev, sb.st_ino};
        return steady;
      };
      std::vector<std::string> av{self_exe};
      if(!core.empty()) { av.push_back("--core"); av.push_back(core); }
      if(base == "oca_hold_manager") { av.push_back("--model"); av.push_back(model); }
      if(base == "oca_trader_manager") { av.push_back("--api"); av.push_back(api); av.push_back("--mode"); av.push_back(mode); }
      av.push_back("start");
      av.push_back("--foreground");
      Manager *mp = m.get();
      m->reexec = [av, mp]() {
        if(mp->paused) setenv("OCA_MGR_PAUSED", mp->reason.c_str(), 1);
        setenv("OCA_MGR_REEXEC", "1", 1);
        std::vector<char *> argv2;
        for(auto &a : av) argv2.push_back(const_cast<char *>(a.c_str()));
        argv2.push_back(nullptr);
        execv(argv2[0], argv2.data());          // the lock is O_CLOEXEC: the new program takes it again
        unsetenv("OCA_MGR_PAUSED");
        unsetenv("OCA_MGR_REEXEC");
      };
    }
    return m->serve(&g_term);
  } catch(const std::exception &e) {
    lg.error(label + ": " + e.what());
    return 1;
  }
}
