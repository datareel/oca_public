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
// oca_ops: the OCA process check (oca_public python/oca_ops/check.py's twin): PASS / WARN / FAIL / INFO lines about
// the jobs of one data root (a core's), printed and written to $OCAproc/oca_process_check.json. Rolling, 24/7:
//
//   job stamps    $OCAproc/<job>.last (automate/oca_run.sh writes it after a good run) against each job's period
//                 (market_follow too; trader = trader_cycle or trader, shorts = shorts_cycle or shorts)
//   managers      each process manager's heartbeat (var/<manager>/heartbeat; a stopped one is INFO)
//   kill switch   $OCA_DATA/trading/KILL
//   accounts      the virtual (and paper) account: cash above a quarter of its start
//   log errors    'Traceback', ' ERROR ' or 'oca_*: ...failed' lines in the logs of the last hour (a coin skipped
//                 for too little history, or a news provider with no key ('ERROR not configured'), is not an error)
//   settings      a refused model settings file ($OCAvar/oca_settings_problems.json): one WARN each, else PASS
//   disk          free space of the data root
// Also writes the admin page's copy in open_crypto's format: $OCAproc/admin/oca_process_checking/oca_process_check.json
// and oca_process_check_index.json (oca_run.sh check uploads proc/admin to the internal site when allowed).
//
//   oca_ops check [--quiet]      exit 0 pass, 1 warn, 2 fail
// ----------------------------------------------------------- //

#include <sys/statvfs.h>

#include <algorithm>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_common/oca_main_guard.h"
#include "oca_env.h"
#include "nlohmann/json.hpp"
#include "pyobj.h"

namespace fs = std::filesystem;
using oca::py::Obj;

int main(int argc, char **argv) {
  std::string cmd = argc > 1 ? argv[1] : "check";
  bool quiet = false;
  for(int i = 2; i < argc; i++) if(std::string(argv[i]) == "--quiet") quiet = true;
  if(cmd != "check") { std::cerr << "usage: oca_ops check [--quiet]\n"; return 64; }
  oca::Env env = oca::load_env();
  std::string proc = env.get("OCAproc", env.proc()), logs = env.get("OCAlogs", env.logs()), trading = env.get("OCAtrading", env.data + "/trading");
  int64_t now = (int64_t)time(nullptr);
  // each job's newest good-run stamp ($OCAproc/<job>.last); the trader and shorts areas take the newest of the
  // manager's per-cycle jobs (trader_cycle, shorts_cycle) and a hand run (trader, shorts)
  struct Job { const char *area; std::vector<std::string> stamps; int warn, fail; };
  const std::vector<Job> jobs = {{"market_follow", {"market_follow"}, 15 * 60, 60 * 60}, {"cip", {"cip"}, 40 * 60, 2 * 3600},
                                 {"trader", {"trader_cycle", "trader"}, 15 * 60, 60 * 60}, {"news", {"news"}, 40 * 60, 3 * 3600},
                                 {"shorts", {"shorts_cycle", "shorts"}, 15 * 60, 60 * 60}, {"tam", {"tam"}, 2 * 3600, 6 * 3600},
                                 {"fam", {"fam"}, 5 * 3600, 12 * 3600}, {"validate", {"validate"}, 26 * 3600, 50 * 3600},
                                 {"patterns", {"patterns"}, 8 * 86400, 15 * 86400}};
  Obj checks = Obj::new_list();
  auto line = [&](const std::string &level, const std::string &area, const std::string &text) {
    Obj l = Obj::new_dict();
    l.set("level", Obj::str(level)); l.set("area", Obj::str(area)); l.set("text", Obj::str(text));
    checks.push(l);
  };
  char b[256];
  for(auto &j : jobs) {
    long long newest = -1;
    std::string bad_stamp;
    for(auto &n : j.stamps) {
      std::string p = proc + "/" + n + ".last";
      if(!fs::exists(p)) continue;
      std::ifstream in(p);
      long long t = 0;
      if(!(in >> t)) { bad_stamp = p; continue; }
      newest = std::max(newest, t);
    }
    if(newest < 0) { if(!bad_stamp.empty()) line("FAIL", j.area, "unreadable stamp " + bad_stamp); else line("INFO", j.area, "no good run yet"); continue; }
    double age = (double)(now - newest);
    snprintf(b, sizeof(b), "last good run %.0f minutes ago", age / 60);
    line(age > j.fail ? "FAIL" : age > j.warn ? "WARN" : "PASS", j.area, b);
  }
  // the process managers (var/<manager>/heartbeat, touched every loop; a `stopped` file = stopped by hand)
  {
    std::string var = env.get("OCAvar", env.data + "/var");
    std::vector<std::string> units;
    if(fs::is_directory(var))
      for(auto it = fs::recursive_directory_iterator(var); it != fs::recursive_directory_iterator(); ++it) {
        if(it->is_directory() && it.depth() >= 3) it.disable_recursion_pending();   // manager folders: var/a, var/a/b, var/a/b/c
        if(it->is_regular_file() && it->path().filename() == "state.json" && it->path().string().find("_manager") != std::string::npos)
          units.push_back(fs::relative(it->path().parent_path(), var).string());
      }
    std::sort(units.begin(), units.end());
    for(auto &u : units) {
      std::string d = var + "/" + u;
      if(fs::exists(d + "/stopped")) { line("INFO", u, "stopped by hand (start it to resume)"); continue; }
      if(!fs::exists(d + "/heartbeat")) { line("WARN", u, "no heartbeat yet"); continue; }
      auto mt = fs::last_write_time(d + "/heartbeat");
      auto sys = std::chrono::time_point_cast<std::chrono::seconds>(mt - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
      double age = (double)(now - (int64_t)std::chrono::system_clock::to_time_t(sys));
      snprintf(b, sizeof(b), "heartbeat %.0f seconds ago", age);
      line(age > 600 ? "FAIL" : age > 180 ? "WARN" : "PASS", u, b);
    }
  }
  std::string kill = trading + "/KILL";
  if(fs::exists(kill)) {
    std::ifstream in(kill);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string t = ss.str();
    while(!t.empty() && isspace((unsigned char)t.back())) t.pop_back();
    line("FAIL", "kill switch", "tripped: " + t.substr(0, 200));
  } else line("PASS", "kill switch", "clear");
  for(const char *mode : {"virtual", "paper"}) {
    std::string acct = trading + "/coinbase/" + mode + "/account.json";
    std::string area = std::string(mode) + " account";
    if(!fs::exists(acct)) { if(std::string(mode) == "virtual") line("INFO", area, "none yet"); continue; }
    try {
      std::ifstream in(acct);
      std::stringstream ss;
      ss << in.rdbuf();
      Obj a = oca::py::loads(ss.str());
      double cash = a.get("cash") ? a.get("cash")->num() : 0, start = a.get("start_cash") && a.get("start_cash")->truthy() ? a.get("start_cash")->num() : 0;
      snprintf(b, sizeof(b), "cash %.2f of %.2f start", cash, start);
      line(cash < 0.25 * start ? "FAIL" : "PASS", area, b);
    } catch(...) { line("FAIL", area, "unreadable " + acct); }
  }
  std::vector<std::string> bad;
  if(fs::is_directory(logs))
    for(auto &e : fs::directory_iterator(logs)) {
      if(e.path().extension() != ".log") continue;
      auto mt = fs::last_write_time(e.path());
      auto sys = std::chrono::time_point_cast<std::chrono::seconds>(mt - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
      if(now - (int64_t)std::chrono::system_clock::to_time_t(sys) > 3600) continue;
      std::ifstream in(e.path());
      std::string l;
      // a day log holds many runs (oca_run.sh, 12/05): only the runs that started in the last hour count; a run's
      // "<job> start YYYY-MM-DD HH:MM:SS" line opens it (lines before any start line count, as in a per-run log)
      bool recent = true;
      while(std::getline(in, l)) {
        size_t sp = l.find(" start ");
        if(sp != std::string::npos && sp > 0 && l.find(' ') == sp && l.size() >= sp + 26) {
          struct tm tmv{};
          if(strptime(l.c_str() + sp + 7, "%Y-%m-%d %H:%M:%S", &tmv)) { tmv.tm_isdst = -1; recent = now - (int64_t)mktime(&tmv) <= 3600; }
        }
        // a line that carries its own time (the managers' long-lived logs: "YYYY-MM-DD HH:MM:SS,mmm LEVEL ...", no
        // start lines) counts only when that time is in the last hour (12/11/2026: a 11/23 ALERT line in
        // oca_news_manager.log was the "first" error of every check for weeks)
        bool line_recent = recent;
        if(l.size() >= 19 && isdigit((unsigned char)l[0]) && l[4] == '-' && l[7] == '-' && l[10] == ' ' && l[13] == ':') {
          struct tm lt{};
          if(strptime(l.c_str(), "%Y-%m-%d %H:%M:%S", &lt)) { lt.tm_isdst = -1; line_recent = now - (int64_t)mktime(&lt) <= 3600; }
        }
        if(!line_recent) continue;
        if((l.find("Traceback") != std::string::npos || l.find(" ERROR ") != std::string::npos || l.find("ERROR:") != std::string::npos ||
            l.find("BROKER ERROR") != std::string::npos) && l.find("hourly bars, need at least") == std::string::npos &&
           l.find("ERROR not configured") == std::string::npos)
          bad.push_back(e.path().filename().string() + ": " + l.substr(0, 160));
      }
    }
  if(bad.empty()) line("PASS", "logs", "no errors in the last hour");
  else line("WARN", "logs", std::to_string(bad.size()) + " error lines in the last hour; first: " + bad[0]);
  // a refused model settings file (var/oca_settings_problems.json, cpp/oca_common/model_settings.h): one WARN each
  {
    std::string probs = env.get("OCAvar", env.var()) + "/oca_settings_problems.json";
    nlohmann::json doc = nlohmann::json::object();
    if(fs::exists(probs)) {
      try { std::ifstream in(probs); doc = nlohmann::json::parse(in); }
      catch(...) { doc = {{"oca_settings_problems.json", {{"error", "unreadable"}}}}; }
    }
    if(doc.is_object())
      for(auto it = doc.begin(); it != doc.end(); ++it) {      // nlohmann objects iterate in sorted key order
        std::string err = "None";
        if(it->is_object() && it->contains("error")) err = (*it)["error"].is_string() ? (*it)["error"].get<std::string>() : (*it)["error"].dump();
        line("WARN", "settings", it.key() + ".json refused (the defaults are used): " + err);
      }
    if(doc.empty() || doc.is_null())
      line("PASS", "settings", "model settings files good (etc/oca_cip.json, oca_tam.json, oca_fam.json)");
  }
  struct statvfs sv;
  if(fs::is_directory(env.data) && statvfs(env.data.c_str(), &sv) == 0) {
    double free_gb = (double)sv.f_bavail * sv.f_frsize / (1024.0 * 1024 * 1024);
    snprintf(b, sizeof(b), "%.1f GB free", free_gb);
    line(free_gb < 2 ? "FAIL" : free_gb < 10 ? "WARN" : "PASS", "disk", b);
  }
  std::string worst = "INFO";
  for(const char *lv : {"FAIL", "WARN", "PASS"}) {
    bool any = false;
    for(auto &c : checks.list) if(c.get("level")->text() == lv) any = true;
    if(any) { worst = lv; break; }
  }
  time_t tt = (time_t)now;
  struct tm u;
  gmtime_r(&tt, &u);
  char gen[40];
  strftime(gen, sizeof(gen), "%Y-%m-%dT%H:%M:%S+00:00", &u);
  Obj doc = Obj::new_dict();
  doc.set("generated", Obj::str(gen)); doc.set("data", Obj::str(env.data)); doc.set("worst", Obj::str(worst)); doc.set("checks", checks);
  fs::create_directories(proc);
  { std::ofstream f(proc + "/oca_process_check.json.tmp"); f << doc.dumps(1); }
  fs::rename(proc + "/oca_process_check.json.tmp", proc + "/oca_process_check.json");
  // the admin page's copy (open_crypto's admin_check.py format, read by the site's oca_admin_page/processing.php):
  // $OCAproc/admin/oca_process_checking/oca_process_check.json and _index.json (the last 96 runs, newest first)
  {
    std::string adir = proc + "/admin/oca_process_checking";
    fs::create_directories(adir);
    struct tm lt;
    localtime_r(&tt, &lt);
    char lgen[40];
    strftime(lgen, sizeof(lgen), "%Y-%m-%dT%H:%M:%S", &lt);
    static const char *jobs_areas[] = {"market_follow", "cip", "trader", "news", "shorts", "tam", "fam", "validate", "patterns"};
    Obj achecks = Obj::new_list();
    long long nf = 0, nw = 0, ni = 0, np = 0;
    Obj problems = Obj::new_list();
    for(auto &c : checks.list) {
      std::string area = c.get("area")->text(), level = c.get("level")->text(), cat = "other";
      for(auto j : jobs_areas) if(area == j) cat = "jobs";
      if(area.find("_manager") != std::string::npos) cat = "managers";
      else if(area == "kill switch") cat = "kill";
      else if(area.size() > 8 && area.compare(area.size() - 7, 7, "account") == 0) cat = "account";
      else if(area == "logs" || area == "disk") cat = area;
      Obj x = Obj::new_dict();
      x.set("category", Obj::str(cat)); x.set("check", Obj::str(area)); x.set("status", Obj::str(level)); x.set("detail", c.get("text") ? *c.get("text") : Obj::str(""));
      achecks.push(x);
      nf += level == "FAIL"; nw += level == "WARN"; ni += level == "INFO"; np += level == "PASS";
      if(level == "FAIL" || level == "WARN") problems.push(Obj::str(cat + ": " + area));
    }
    Obj counts = Obj::new_dict();
    counts.set("FAIL", Obj::integer(nf)); counts.set("WARN", Obj::integer(nw)); counts.set("INFO", Obj::integer(ni)); counts.set("PASS", Obj::integer(np));
    std::string overall = nf ? "FAIL" : nw ? "WARN" : "PASS";
    Obj res = Obj::new_dict();
    res.set("generated", Obj::str(lgen)); res.set("generated_ts", Obj::integer(now)); res.set("overall", Obj::str(overall));
    res.set("counts", counts); res.set("checks", achecks);
    { std::ofstream f(adir + "/oca_process_check.json.tmp"); f << res.dumps(1); }
    fs::rename(adir + "/oca_process_check.json.tmp", adir + "/oca_process_check.json");
    Obj runs = Obj::new_list();
    Obj first = Obj::new_dict();
    first.set("generated", Obj::str(lgen)); first.set("overall", Obj::str(overall)); first.set("counts", counts); first.set("problems", problems);
    runs.push(first);
    try {
      std::ifstream in(adir + "/oca_process_check_index.json");
      std::stringstream ss;
      ss << in.rdbuf();
      if(!ss.str().empty()) {
        Obj old = oca::py::loads(ss.str());
        const Obj *r = old.get("runs");
        if(r) for(auto &x : r->list) if(runs.list.size() < 96) runs.push(x);
      }
    } catch(...) {}
    Obj idx = Obj::new_dict();
    idx.set("runs", runs);
    { std::ofstream f(adir + "/oca_process_check_index.json.tmp"); f << idx.dumps(1); }
    fs::rename(adir + "/oca_process_check_index.json.tmp", adir + "/oca_process_check_index.json");
  }
  if(!quiet || worst != "PASS")
    for(auto &c : checks.list) std::cout << c.get("level")->text() << "  " << c.get("area")->text() << ": " << c.get("text")->text() << "\n";
  return worst == "FAIL" ? 2 : worst == "WARN" ? 1 : 0;
}
