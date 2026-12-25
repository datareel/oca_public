// ----------------------------------------------------------- //
// C++ Header File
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
// manager.h: the OCA process managers (owner 11/19: managers replace the crons for the model cycles; cron keeps only
// `ensure`; C++ in production, Python in oca_public python/oca_managers/manager.py: the same names, config keys, files
// and slots). One manager process runs one schedule, one child job at a time, 24/7 on US Eastern wall-clock time:
//
//   oca_cip_manager               market_follow (the market download) every follow_every_min (5) at :02 :07 ...;
//                                 cip -> cip_feed -> cone_forecast (-> shorts_scan when shorts_enabled) every cadence_min (15)
//                                 on :00 :15 :30 :45; daily
//                                 00:05 market_import (production only), 00:40 validate -> cone_score, 01:00
//                                 regression_fit -> cone_fit -> tam_cone_fit -> fam_cone_fit, Sunday 02:20 patterns;
//                                 tasks: site_export (the ocacore.com file) at :05 :20 :35 :50, daily 23:58 after the flatten
//   oca_trader_manager/<api>/<mode>  trader_cycle (+ shorts_cycle when shorts_enabled) every cycle_sec (60) while the
//                                 plan is for today; flatten at flatten_at (23:55), none from then to midnight
//   oca_hold_manager/<model>      tam -> tam_cone_forecast every hour at :10, fam -> fam_cone_forecast every 4 hours at :20
//   oca_news_manager              tasks [{every_min, offset_min, jobs}]: news at :05 :20 :35 :50, check at :08 :23 ...
//
// A slot runs once; one missed by more than catchup_min is dropped; a failed job (rc not 0 / 2) ends its chain; of the
// trader's cycles only the newest runs; while paused a slot is logged as skipped (the flatten still runs).
// Files: $OCA_DATA/var/<name>/ lock, state.json, history.jsonl, control/, heartbeat, stopped; config
// $OCA_DATA/etc/<base>.json (etc/oca_hold_manager/<model>.json); log logs/<base>.log; children logs/<base>_<job>_<day>.log.
// Every child is automate/oca_run.sh [--core NAME] JOB, so the jobs' own locks and refusals stay in charge. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_MANAGERS_MANAGER_H__
#define __OCA_MANAGERS_MANAGER_H__

#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "oca_clock.h"

namespace oca {
namespace mgr {

using json = nlohmann::json;

// ---- small file helpers ----
inline bool exists(const std::string &p) { struct stat st; return ::stat(p.c_str(), &st) == 0; }
inline void make_dirs(const std::string &p) {
  std::string cur;
  for(size_t i = 0; i <= p.size(); i++) {
    if(i == p.size() || p[i] == '/') if(!cur.empty() && !exists(cur)) ::mkdir(cur.c_str(), 0775);
    if(i < p.size()) cur += p[i];
  }
}
inline std::string dir_of(const std::string &p) { size_t s = p.rfind('/'); return s == std::string::npos ? "." : p.substr(0, s); }
inline std::string read_text(const std::string &p) { std::ifstream in(p); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }
inline void write_atomic(const std::string &path, const std::string &text) {
  make_dirs(dir_of(path));
  std::string tmp = path + "." + std::to_string(getpid()) + ".tmp";
  { std::ofstream f(tmp, std::ios::binary); f << text; }
  ::rename(tmp.c_str(), path.c_str());
}
inline std::optional<double> mtime(const std::string &p) {
  struct stat st;
  if(::stat(p.c_str(), &st) != 0) return std::nullopt;
  return (double)st.st_mtim.tv_sec + st.st_mtim.tv_nsec / 1e9;
}
inline double wall_now() { struct timeval tv; gettimeofday(&tv, nullptr); return tv.tv_sec + tv.tv_usec / 1e6; }
inline std::string short_host() { char h[256] = {0}; gethostname(h, sizeof(h) - 1); std::string s = h; return s.substr(0, s.find('.')); }
inline std::string fmt_et(double t, const char *what) {   // "date" / "time" / "stamp" / "log" in US Eastern
  clock::Local l = clock::to_et((int64_t)std::floor(t));
  char b[64];
  std::string w = what;
  if(w == "date") snprintf(b, sizeof(b), "%04d-%02u-%02u", l.year, l.month, l.day);
  else if(w == "compact") snprintf(b, sizeof(b), "%04d%02u%02u", l.year, l.month, l.day);
  else if(w == "time") snprintf(b, sizeof(b), "%02d:%02d:%02d", l.hour, l.minute, l.second);
  else if(w == "hm") snprintf(b, sizeof(b), "%02d:%02d", l.hour, l.minute);
  else snprintf(b, sizeof(b), "%04d-%02u-%02u %02d:%02d:%02d,%03d", l.year, l.month, l.day, l.hour, l.minute, l.second,
                (int)((t - std::floor(t)) * 1000));
  return b;
}

// ---- the log: "<ET time> LEVEL   message" lines ----
struct Log {
  std::string path;
  bool console = false;
  std::vector<std::string> captured;
  bool capture = false;
  std::function<double()> now = wall_now;
  void line(const char *level, const std::string &msg) {
    char lv[16];
    snprintf(lv, sizeof(lv), "%-7s", level);
    std::string l = fmt_et(now(), "log") + " " + lv + " " + msg;
    if(capture) { captured.push_back(l); return; }
    if(console) fprintf(stderr, "%s\n", l.c_str());
    if(!path.empty()) {
      make_dirs(dir_of(path));
      if(FILE *f = fopen(path.c_str(), "a")) { fprintf(f, "%s\n", l.c_str()); fclose(f); }
    }
  }
  void info(const std::string &m) { line("INFO", m); }
  void warning(const std::string &m) { line("WARNING", m); }
  void error(const std::string &m) { line("ERROR", m); }
};

// ---- the state folder ----
struct Files {
  std::string root, lock, state, history, control, heartbeat, stopped;
  Files() {}
  explicit Files(const std::string &r)
      : root(r), lock(r + "/lock"), state(r + "/state.json"), history(r + "/history.jsonl"), control(r + "/control"),
        heartbeat(r + "/heartbeat"), stopped(r + "/stopped") {}
  void create() const { make_dirs(root); make_dirs(control); }
};

inline long lock_pid(const std::string &path) {    // the pid in a held lock, else 0
  int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
  if(fd < 0) return 0;
  long pid = 0;
  if(flock(fd, LOCK_EX | LOCK_NB) == 0) { flock(fd, LOCK_UN); ::close(fd); return 0; }
  char b[32] = {0};
  if(::read(fd, b, sizeof(b) - 1) > 0) pid = atol(b);
  ::close(fd);
  return pid ? pid : -1;
}
inline int take_lock(const std::string &path) {
  make_dirs(dir_of(path));
  int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0664);
  if(fd < 0) return -1;
  if(flock(fd, LOCK_EX | LOCK_NB) != 0) { ::close(fd); return -1; }
  if(ftruncate(fd, 0) == 0) {
    std::string p = std::to_string(getpid()) + "\n";
    if(::write(fd, p.data(), p.size()) < 0) {}
  }
  return fd;
}
inline void beat(const Files &f) {
  int fd = ::open(f.heartbeat.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, 0664);
  if(fd >= 0) { futimens(fd, nullptr); ::close(fd); }
}
inline void append_history(const std::string &path, const json &rec, size_t keep = 2000) {
  std::vector<std::string> lines;
  { std::ifstream in(path); std::string l; while(std::getline(in, l)) if(!l.empty()) lines.push_back(l); }
  lines.push_back(rec.dump());
  if(lines.size() > keep) lines.erase(lines.begin(), lines.end() - keep);
  std::string out;
  for(auto &l : lines) out += l + "\n";
  write_atomic(path, out);
}
inline std::vector<json> read_history(const std::string &path) {
  std::vector<json> out;
  std::ifstream in(path);
  std::string l;
  while(std::getline(in, l)) { try { out.push_back(json::parse(l)); } catch(...) {} }
  return out;
}
inline void send(const Files &f, const json &cmd) {
  f.create();
  char name[64];
  snprintf(name, sizeof(name), "%.6f_%d.json", wall_now(), (int)getpid());
  write_atomic(f.control + "/" + name, cmd.dump() + "\n");
}
inline std::vector<json> take_commands(const Files &f) {
  std::vector<std::string> names;
  if(DIR *d = opendir(f.control.c_str())) {
    while(dirent *e = readdir(d)) { std::string n = e->d_name; if(n.size() > 5 && n.compare(n.size() - 5, 5, ".json") == 0) names.push_back(n); }
    closedir(d);
  }
  std::sort(names.begin(), names.end());
  std::vector<json> out;
  for(auto &n : names) {
    std::string p = f.control + "/" + n;
    try { out.push_back(json::parse(read_text(p))); } catch(...) {}
    ::unlink(p.c_str());
  }
  return out;
}

// ---- clock and children (real, or the plan's fake ones) ----
struct Clock {
  virtual ~Clock() {}
  virtual double now() = 0;
  virtual void sleep(double s) = 0;
};
struct RealClock : Clock {
  double now() override { return wall_now(); }
  void sleep(double s) override { usleep((useconds_t)(s * 1e6)); }
};

struct Child {
  virtual ~Child() {}
  long pid = 0;
  virtual std::optional<int> poll() = 0;   // nullopt while it runs, else the exit code (-signal when killed)
};
struct Spawn {
  std::vector<std::string> argv;
  std::map<std::string, std::string> env;
  std::string out_path;
  std::string job;
};
struct Runner {
  virtual ~Runner() {}
  virtual std::shared_ptr<Child> spawn(const Spawn &s) = 0;
  virtual void killpg(long pid, int sig) = 0;
};

struct RealChild : Child {
  std::optional<int> rc;
  std::optional<int> poll() override {
    if(rc) return rc;
    int st = 0;
    pid_t r = waitpid((pid_t)pid, &st, WNOHANG);
    if(r == 0) return std::nullopt;
    if(r < 0) { rc = -1; return rc; }
    rc = WIFEXITED(st) ? WEXITSTATUS(st) : WIFSIGNALED(st) ? -WTERMSIG(st) : -1;
    return rc;
  }
};
// The environment a job starts with (review 11/21 S1 / step 6): only these names, so a secret that reached the manager
// (a systemd user environment import, a login shell) never reaches a job. Keys come from oca_keys.sh in the job itself.
// OCA_ENV_KEEP adds names (space separated). The same list as oca_public's manager.py JOB_ENV_KEEP.
inline bool job_env_keeps(const std::string &name) {
  static const char *exact[] = {"PATH", "HOME", "USER", "LOGNAME", "SHELL", "LANG", "TZ", "CRON_TZ", "TMPDIR", "PWD", "TERM",
                                "HOSTNAME", "LD_LIBRARY_PATH", "PYTHONPATH", "DISPLAY", "XAUTHORITY", "WAYLAND_DISPLAY",
                                "XDG_RUNTIME_DIR", "DBUS_SESSION_BUS_ADDRESS", "SSH_AUTH_SOCK", "OSA_UPLOAD_KEY", "DRTRADE_GATE"};
  for(const char *e : exact) if(name == e) return true;
  for(const char *p : {"OCA", "LC_", "DRSECRETS_", "EPDB_"}) if(name.rfind(p, 0) == 0) return true;
  if(const char *extra = getenv("OCA_ENV_KEEP")) {
    std::istringstream in(extra);
    std::string w;
    while(in >> w) if(w == name) return true;
  }
  return false;
}
inline void scrub_job_env() {       // in the child, before exec
  std::vector<std::string> drop;
  for(char **e = environ; e && *e; e++) {
    std::string kv = *e, name = kv.substr(0, kv.find('='));
    if(!job_env_keeps(name)) drop.push_back(name);
  }
  for(auto &n : drop) unsetenv(n.c_str());
}

struct RealRunner : Runner {
  std::shared_ptr<Child> spawn(const Spawn &s) override {
    make_dirs(dir_of(s.out_path));
    int out = ::open(s.out_path.c_str(), O_WRONLY | O_CREAT | O_APPEND, 0664);
    if(out < 0) throw std::runtime_error(s.out_path + ": " + strerror(errno));
    pid_t pid = fork();
    if(pid < 0) { ::close(out); throw std::runtime_error(std::string("fork: ") + strerror(errno)); }
    if(pid == 0) {
      setsid();
      int nul = ::open("/dev/null", O_RDONLY);
      if(nul >= 0) dup2(nul, 0);
      dup2(out, 1);
      dup2(out, 2);
      scrub_job_env();
      for(auto &kv : s.env) setenv(kv.first.c_str(), kv.second.c_str(), 1);
      std::vector<char *> av;
      for(auto &a : s.argv) av.push_back(const_cast<char *>(a.c_str()));
      av.push_back(nullptr);
      execv(av[0], av.data());
      fprintf(stderr, "exec %s: %s\n", av[0], strerror(errno));
      _exit(127);
    }
    ::close(out);
    auto c = std::make_shared<RealChild>();
    c->pid = pid;
    return c;
  }
  void killpg(long pid, int sig) override { ::killpg((pid_t)pid, sig); }
};

// ---- the schedule (oca_public python/oca_managers/manager.py Schedule: the same config keys and slots) ----
struct ConfigError : std::runtime_error { explicit ConfigError(const std::string &m) : std::runtime_error(m) {} };

static const int HANG_SEC = 180;
static const size_t HISTORY_KEEP = 2000;
inline const std::vector<std::string> &JOBS() {
  static const std::vector<std::string> v{"market_follow", "cip", "cip_feed", "shorts_scan", "cone_forecast", "market_import", "validate", "cone_score", "regression_fit",
                                          "cone_fit", "trader_cycle", "shorts_cycle", "winter_cycle", "flatten", "tam", "fam", "news", "check", "patterns",
                                          "tam_cone_forecast", "fam_cone_forecast", "tam_cone_fit", "fam_cone_fit", "db_import", "archive", "hourly_report", "breaking", "scoreboard", "site_export", "event_wake", "pl_report"};
  return v;
}
inline bool known_job(const std::string &j) { return std::find(JOBS().begin(), JOBS().end(), j) != JOBS().end(); }

// The defaults per manager kind (oca_cip_manager, oca_trader_manager, oca_hold_manager/<model>, oca_news_manager).
// Production adds the 00:05 market_import, the 00:15 db_import (the C++ object database imports of yesterday) and the
// 01:10 archive (gzip the old run history, drop old job logs) and the 01:20 core scoreboard (11/24) to oca_public's CIP
// days (both sides run site_export, the ocacore.com file, at :05 :20 :35 :50 and 23:58 since 12/04/2026)
// days, and the news manager's hourly
// report at :01 (owner 11/23; automate/oca_run.sh hourly_report, production root only).
inline json default_config(const std::string &kind) {
  if(kind == "oca_cip_manager")
    return json::parse(R"JSON({"cadence_min": 15, "catchup_min": 5, "timeout_sec": 1500,
      "follow_every_min": 5, "follow_offset_min": 2, "shorts_enabled": false,
      "daily": [{"at": "00:05", "jobs": ["market_import"]}, {"at": "00:15", "jobs": ["db_import"]},
                {"at": "00:40", "jobs": ["validate", "cone_score"]},
                {"at": "01:00", "jobs": ["regression_fit", "cone_fit", "tam_cone_fit", "fam_cone_fit"]},
                {"at": "01:10", "jobs": ["archive"]}, {"at": "01:20", "jobs": ["scoreboard"]},
                {"at": "02:20", "days": [6], "jobs": ["patterns"]}, {"at": "23:58", "jobs": ["site_export"]},
                {"at": "23:59", "jobs": ["pl_report"]}],
      "tasks": [{"every_min": 15, "offset_min": 5, "jobs": ["site_export"]}]})JSON");
  if(kind == "oca_trader_manager")
    return json::parse(R"JSON({"api": "coinbase", "mode": "virtual", "cycle_sec": 60, "catchup_min": 5, "flatten_at": "23:55",
      "shorts_enabled": false, "timeout_sec": 240})JSON");
  if(kind == "oca_hold_manager/tam") return json::parse(R"JSON({"every_min": 60, "offset_min": 10, "catchup_min": 5, "timeout_sec": 1800})JSON");
  if(kind == "oca_hold_manager/fam") return json::parse(R"JSON({"every_min": 240, "offset_min": 20, "catchup_min": 5, "timeout_sec": 3600})JSON");
  if(kind == "oca_news_manager")
    return json::parse(R"JSON({"catchup_min": 5, "timeout_sec": 600,
      "tasks": [{"every_min": 15, "offset_min": 5, "jobs": ["news"]}, {"every_min": 15, "offset_min": 8, "jobs": ["check"]},
                {"every_min": 60, "offset_min": 1, "jobs": ["hourly_report"]}, {"every_min": 5, "offset_min": 2, "jobs": ["breaking"]}]})JSON");
  throw ConfigError("unknown manager " + kind);
}

inline int hhmm(const json &v, const std::string &what) {
  if(!v.is_string()) throw ConfigError(what + " must be an HH:MM time");
  int m = clock::parse_hhmm(v.get<std::string>());
  if(m < 0) throw ConfigError(what + ": bad HH:MM time " + v.dump());
  return m;
}

// The defaults updated with the config file (a top-level update, as dict.update), checked
inline json load_config(const std::string &kind, const std::string &path, const std::string &mode_unit = "") {
  json c = default_config(kind);
  if(kind == "oca_trader_manager" && !mode_unit.empty()) c["mode"] = mode_unit;     // each unit's own mode by default
  if(!path.empty() && exists(path)) {
    json d;
    try { d = json::parse(read_text(path)); } catch(const std::exception &e) { throw ConfigError(path + ": " + e.what()); }
    if(!d.is_object()) throw ConfigError(path + " must hold a JSON object");
    for(auto &kv : d.items()) c[kv.key()] = kv.value();
  }
  auto pos_int = [&](const char *k) { if(c.contains(k) && (!c[k].is_number_integer() || c[k].get<long long>() < 0)) throw ConfigError(std::string(k) + " must be a whole number"); };
  for(const char *k : {"cadence_min", "catchup_min", "timeout_sec", "cycle_sec", "every_min", "offset_min", "follow_every_min", "follow_offset_min"}) pos_int(k);
  for(const char *k : {"cadence_min", "every_min", "cycle_sec"}) if(c.contains(k) && c[k].get<long long>() == 0) throw ConfigError(std::string(k) + " must be above 0");
  auto jobs_ok = [&](const json &js, const std::string &w) {
    if(!js.is_array() || js.empty()) throw ConfigError(w + ": jobs must be a list of job names");
    for(auto &j : js) if(!j.is_string() || !known_job(j.get<std::string>())) throw ConfigError(w + ": unknown job " + j.dump());
  };
  if(c.contains("daily")) for(auto &d : c["daily"]) { hhmm(d.value("at", json()), "daily at"); jobs_ok(d.value("jobs", json()), "daily " + d.value("at", "")); }
  if(c.contains("tasks")) for(auto &t : c["tasks"]) { if(!t.value("every_min", json()).is_number_integer() || t["every_min"].get<int>() <= 0) throw ConfigError("tasks: every_min"); jobs_ok(t.value("jobs", json()), "tasks"); }
  if(c.contains("flatten_at")) hhmm(c["flatten_at"], "flatten_at");
  if(kind == "oca_trader_manager") {
    std::string m = c.value("mode", "virtual");
    if(m != "virtual" && m != "paper" && m != "live_preview")
      throw ConfigError("mode must be virtual, paper or live_preview (live is refused in this version)");
    if(!mode_unit.empty() && m != mode_unit) throw ConfigError("config mode " + m + " is not this unit's mode " + mode_unit);
  }
  return c;
}

struct Slot { int64_t t; std::vector<std::string> jobs; std::string tag; };

// An ET wall-clock minute of a day as a real time: the first one on the fall-back night, and a minute the spring-forward
// night skips read with the standard offset (02:10 -> 03:10 EDT), as oca_public's _at
inline int64_t at_minute(int64_t days, int minute) {
  int y; unsigned m, d;
  clock::civil_from_days(days, y, m, d);
  return clock::et_to_utc(y, m, d, minute / 60, minute % 60, 0);
}

inline std::vector<Slot> day_slots(const std::string &kind, const json &c, int64_t days) {
  std::vector<Slot> out;
  if(kind == "oca_cip_manager") {
    int step = c["cadence_min"].get<int>();
    std::vector<std::string> chain{"cip", "cip_feed", "cone_forecast"};
    if(c.value("shorts_enabled", false)) chain.push_back("shorts_scan");     // the futures candidates for the shorts
    for(int m = 0; m < 1440; m += step) out.push_back({at_minute(days, m), chain, "cip"});
    int fe = c.value("follow_every_min", 0);
    if(fe > 0)
      for(int m = c.value("follow_offset_min", 2) % fe; m < 1440; m += fe) out.push_back({at_minute(days, m), {"market_follow"}, "market_follow"});
    int wd = clock::weekday_of_days(days);
    for(auto &d : c.value("daily", json::array())) {
      if(d.contains("days") && !d["days"].is_null()) {
        bool on = false;
        for(auto &x : d["days"]) if(x.is_number_integer() && x.get<int>() == wd) on = true;
        if(!on) continue;
      }
      std::vector<std::string> jobs;
      for(auto &j : d["jobs"]) jobs.push_back(j.get<std::string>());
      out.push_back({at_minute(days, clock::parse_hhmm(d["at"].get<std::string>())), jobs, jobs[0]});
    }
    // 12/04: the ocacore.com site export (site_export) every 15 minutes after the CIP chain, :05 :20 :35 :50
    for(auto &t : c.value("tasks", json::array())) {
      int every = t["every_min"].get<int>(), off = t.value("offset_min", 0);
      std::vector<std::string> jobs;
      for(auto &j : t["jobs"]) jobs.push_back(j.get<std::string>());
      for(int m = off % every; m < 1440; m += every) out.push_back({at_minute(days, m), jobs, jobs[0]});
    }
  } else if(kind.rfind("oca_hold_manager/", 0) == 0) {
    std::string model = kind.substr(17);
    int every = c["every_min"].get<int>(), off = c["offset_min"].get<int>();
    for(int m = off % every; m < 1440; m += every) out.push_back({at_minute(days, m), {model, model + "_cone_forecast"}, model});
  } else if(kind == "oca_news_manager") {
    for(auto &t : c["tasks"]) {
      int every = t["every_min"].get<int>(), off = t.value("offset_min", 0);
      std::vector<std::string> jobs;
      for(auto &j : t["jobs"]) jobs.push_back(j.get<std::string>());
      for(int m = off % every; m < 1440; m += every) out.push_back({at_minute(days, m), jobs, jobs[0]});
    }
  } else if(kind == "oca_trader_manager") {
    int flat = clock::parse_hhmm(c.value("flatten_at", "23:55"));
    int step = std::max(1, c.value("cycle_sec", 60));
    std::vector<std::string> jobs{"trader_cycle"};
    if(c.value("shorts_enabled", false)) jobs.push_back("shorts_cycle");
    if(c.value("winter_enabled", false)) jobs.push_back("winter_cycle");     // the winter book (oca_winter, 12/08)
    int64_t start = at_minute(days, 0), end = at_minute(days, flat);
    for(int64_t t = start; t < end; t += step) out.push_back({t, jobs, "cycle"});
    out.push_back({end, {"flatten"}, "flatten"});
  }
  std::stable_sort(out.begin(), out.end(), [](const Slot &a, const Slot &b) { return a.t < b.t; });
  return out;
}

// ---- the manager ----
// ---- alerts (osa_prod mgr_core alert_trouble's twin: email, short text and phone push through automate/oca_alert.sh) ----
// A job that fails ALERT_FAILS times in a row (rc other than 0 / 2) and a manager that ensure finds hung, or has to
// start twice in 10 minutes, send one push; at most one per manager and reason every 30 minutes (<state>/alerts.json);
// a job that recovers after an alert sends one "recovered" push. Production core only (a candidate core sends none).
// OCA_ALERT_CMD names another sender (tests); ~/.config/oca/alerts.env configures the channels (OCA_ALERT_PUSH=off).
static const int ALERT_FAILS = 3;
static const double ALERT_QUIET_SEC = 1800;
using AlertFn = std::function<void(const std::string &)>;

// true when KEY may alert now; then records it (the 30 min quiet time starts)
inline bool alert_due(const Files &f, const std::string &key, const std::string &reason, double now, bool always = false) {
  std::string path = f.root + "/alerts.json";
  json a;
  try { a = json::parse(read_text(path)); } catch(...) { a = json::object(); }
  if(!a.is_object()) a = json::object();
  if(!always && a.contains(key) && a[key].is_object() && a[key].value("at", 0.0) > now - ALERT_QUIET_SEC) return false;
  a[key] = json{{"at", now}, {"local", fmt_et(now, "stamp")}, {"reason", reason}};
  make_dirs(f.root);
  write_atomic(path, a.dump(1));
  return true;
}

// the alert (oca_alert.sh SUBJECT, the text on stdin), in the background: a grandchild with none of the manager's open files (its lock, a job's pipe), its own
// session, a 120 s limit; the manager never waits for Pushover
inline void push_alert(const std::string &repo, const std::string &text, const std::string &subject = "") {
  std::string cmd = getenv("OCA_ALERT_CMD") ? getenv("OCA_ALERT_CMD") : repo + "/automate/oca_alert.sh";
  std::string subj = subject.empty() ? "OCA PROD manager trouble on " + short_host() : subject;
  pid_t p = fork();
  if(p < 0) return;
  if(p == 0) {
    if(fork() != 0) _exit(0);
    setsid();
    int nul = ::open("/dev/null", O_RDWR);
    if(nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); }
    for(int fd = 3; fd < 1024; fd++) ::close(fd);
    execl("/bin/sh", "sh", "-c", "printf '%s\\n' \"$1\" | timeout 400 \"$2\" \"$3\"", "sh", text.c_str(), cmd.c_str(), subj.c_str(), (char *)nullptr);
    _exit(127);
  }
  int st;
  waitpid(p, &st, 0);
}

struct Manager {
  std::string name, kind, core, repo, config_path, logs_dir, base, mode_unit;
  Files files;
  json cfg;
  Clock &clk;
  Runner &runner;
  Log &log;
  std::map<std::string, std::string> child_env;
  std::optional<double> cfg_mtime;
  std::function<std::string()> plan_day;        // the current plan's Trading_Day ('' without one)

  struct Running { std::shared_ptr<Child> proc; std::string job, why, out; double slot = 0, start = 0; std::optional<double> killed; };
  std::optional<Running> child;
  struct Queued { std::string job; double slot; std::string why; };
  std::deque<Queued> queue;                     // the rest of the current slot's chain (and jobs asked for by hand)
  std::set<std::string> done;                   // "<tag>@<utc>" slot keys
  json last_run;
  bool stopping = false, paused = false;
  double started = 0;
  std::string reason;
  int lock_fd = -1;
  AlertFn alert;                                // a phone push (none: no alerts, e.g. a candidate core or the plan)
  std::string label;                            // the manager's name in an alert ("oca_trader_manager/coinbase/virtual")
  // the supervisor (owner 12/04/2026, the production CIP manager only): automate/oca_supervise.sh once a minute, which
  // runs `ensure` for every manager of automate/oca_managers.list (their crontab lines are gone); empty = none
  std::vector<std::string> supervise_argv;
  std::shared_ptr<Child> sup;
  double sup_start = 0;
  int64_t sup_minute = -1;
  json sup_last;
  std::map<std::string, int> fails;             // job -> failed runs in a row
  // the program's own update (owner 12/23/2026: "add, change, or remove a core without a restart"): when the manager's
  // program file is replaced by a new build (automate/oca_build.sh and rsync rename a new file in), the manager starts
  // itself again into it at the first quiet moment (no job, nothing queued, no supervisor run), with the same pid and
  // arguments (exec): the slots already run come back from history.jsonl, a pause carries over. Checked every 10 s; a
  // new file must look the same on two checks in a row. Config "reload_on_update": false keeps the old program.
  std::function<bool()> program_updated;        // none: never (tests, the plan)
  std::function<void()> reexec;                 // returns only when the exec failed
  int64_t update_tick = -1;
  void self_update(double now) {
    if(!program_updated || !reexec || child || !queue.empty() || sup || stopping) return;
    int64_t tick = (int64_t)std::floor(now / 10.0);
    if(tick == update_tick) return;
    update_tick = tick;
    if(!cfg.value("reload_on_update", true) || !program_updated()) return;
    log.info("the program file was updated: starting again into the new build (same pid; no slot runs twice)");
    state_last.clear();
    write_state(now);
    reexec();
    log.error("could not start the new build; the old one keeps running until a restart");
    program_updated = nullptr;
  }
  // performance review 12/04: the slots of a day are made once per day and config (a trader's day is ~1,435 slots, made
  // six times a second before), and state.json is written when it changes (at least every STATE_EVERY_SEC for its
  // heartbeat field; hang checks read the heartbeat file, which is still touched every loop)
  std::map<int64_t, std::vector<Slot>> slot_cache;
  std::string state_last;
  double state_at = -1e18;
  int64_t prune_minute = -1;
  static constexpr double STATE_EVERY_SEC = 30;
  const std::vector<Slot> &slots_of(int64_t day) {
    auto it = slot_cache.find(day);
    if(it != slot_cache.end()) return it->second;
    for(auto c = slot_cache.begin(); c != slot_cache.end();) c = c->first < day - 2 ? slot_cache.erase(c) : std::next(c);   // keeps yesterday, today and tomorrow
    return slot_cache.emplace(day, day_slots(kind, cfg, day)).first->second;
  }
  std::set<std::string> alerted;                // jobs with a failure alert out (a recovery sends one more)
  // the OSA event bus (owner 12/08: "OSA now has an event processor that goes directly to the cores the instant the
  // event hits"): a CIP manager with event_wake true in its config watches $OCA_OSA_BUS/wake (rewritten by OSA on every
  // event) and runs the event_wake job (the core's AI trade plan with the new events) at once, at most every
  // event_gap_sec (60); a wake while a job runs waits for it. The mtime at start is the baseline (a restart runs none).
  std::optional<double> bus_seen;
  bool bus_init = false, bus_pending = false;
  double bus_last = -1e18;
  std::string bus_wake_path() const { const char *e = getenv("OCA_OSA_BUS"); return e && *e ? std::string(e) + "/wake" : std::string(); }
  void event_bus(double now) {
    if(kind != "oca_cip_manager" || !cfg.value("event_wake", false)) return;
    std::string p = bus_wake_path();
    if(p.empty()) return;
    auto m = mtime(p);
    if(!bus_init) { bus_init = true; bus_seen = m; return; }
    if(m && (!bus_seen || *m > *bus_seen)) { bus_seen = m; bus_pending = true; }
    if(!bus_pending || child || !queue.empty() || paused || stopping) return;
    if(now - bus_last < cfg.value("event_gap_sec", 60)) return;
    bus_pending = false;
    bus_last = now;
    queue.push_back({"event_wake", now, "osa event bus"});
  }

  Manager(const std::string &n, const std::string &k, const std::string &c, const std::string &r, const std::string &cfg_path,
          const Files &f, const std::string &logs, const std::string &b, Clock &ck, Runner &rn, Log &lg, const std::string &mode = "")
      : name(n), kind(k), core(c), repo(r), config_path(cfg_path), logs_dir(logs), base(b), mode_unit(mode), files(f), clk(ck), runner(rn), log(lg) {
    cfg = load_config(kind, config_path, mode_unit);
    cfg_mtime = mtime(config_path);
    started = clk.now();
  }

  bool acquire() {
    files.create();
    lock_fd = take_lock(files.lock);
    if(lock_fd < 0) return false;
    // the slots already run (a restart does not run them again)
    for(auto &h : read_history(files.history)) {
      if(!h.contains("slot") || !h["slot"].is_number() || !h.contains("job") || !h["job"].is_string()) continue;
      std::string j = h["job"].get<std::string>();
      done.insert((j == "trader_cycle" || j == "shorts_cycle" || j == "winter_cycle" ? std::string("cycle") : j) + "@" + std::to_string((int64_t)std::llround(h["slot"].get<double>())));
    }
    ::unlink(files.stopped.c_str());
    trim_history();
    return true;
  }

  void trim_history() {
    std::vector<std::string> lines;
    { std::ifstream in(files.history); std::string l; while(std::getline(in, l)) lines.push_back(l); }
    if(lines.size() <= HISTORY_KEEP) return;
    std::string out;
    for(size_t i = lines.size() - HISTORY_KEEP; i < lines.size(); i++) out += lines[i] + "\n";
    write_atomic(files.history, out);
  }
  void history(const json &rec) {
    make_dirs(files.root);
    if(FILE *f = fopen(files.history.c_str(), "a")) { fprintf(f, "%s\n", rec.dump().c_str()); fclose(f); }
  }

  void hot_reload() {
    auto m = mtime(config_path);
    if(m == cfg_mtime) return;
    cfg_mtime = m;
    try { cfg = load_config(kind, config_path, mode_unit); slot_cache.clear(); log.info("config reloaded"); }
    catch(const std::exception &e) { log.error(std::string("config not reloaded: ") + e.what() + " (the last good config stays)"); }
  }

  void controls() {
    for(auto &doc : take_commands(files)) {
      std::string cmd = doc.value("cmd", "");
      log.info("command: " + cmd + (doc.contains("job") ? " " + doc["job"].dump() : ""));
      if(cmd == "pause") { paused = true; reason = doc.value("reason", "paused by hand"); }
      else if(cmd == "resume") { paused = false; reason = ""; }
      else if(cmd == "reload") cfg_mtime = -1.0;
      else if(cmd == "stop") stopping = true;
      else if(cmd == "run" && doc.contains("job") && doc["job"].is_string() && known_job(doc["job"].get<std::string>()))
        queue.push_back({doc["job"].get<std::string>(), clk.now(), "by hand"});
    }
  }

  void launch(const std::string &job, double slot, const std::string &why) {
    double now = clk.now();
    Spawn s;
    s.job = job;
    s.argv = {repo + "/automate/oca_run.sh"};
    if(!core.empty()) { s.argv.push_back("--core"); s.argv.push_back(core); }
    s.argv.push_back(job);
    s.env = child_env;
    s.out_path = logs_dir + "/" + base + "_" + job + "_" + fmt_et(now, "compact") + ".log";
    Running r;
    r.proc = runner.spawn(s);
    r.job = job; r.slot = slot; r.why = why; r.start = now; r.out = s.out_path;
    child = r;
    log.info(job + " started, pid " + std::to_string(r.proc->pid) + " (" + why + ")");
  }

  void reap() {
    if(!child) return;
    Running &c = *child;
    double now = clk.now();
    auto rc = c.proc->poll();
    double limit = cfg.value("timeout_sec", 900);
    if(!rc && !c.killed && now - c.start > limit) {
      log.warning(c.job + " timed out after " + std::to_string((int)limit) + " s: interrupting it");
      c.killed = now;
      runner.killpg(c.proc->pid, SIGINT);
    } else if(!rc && c.killed && now - *c.killed > 15) {
      runner.killpg(c.proc->pid, SIGKILL);
    }
    if(!rc) return;
    last_run = json{{"job", c.job}, {"slot", c.slot}, {"start", c.start}, {"end", now}, {"rc", *rc}};
    json rec = last_run;
    rec["why"] = c.why;
    history(rec);
    log.line(*rc == 0 || *rc == 2 ? "INFO" : "WARNING", c.job + " rc " + std::to_string(*rc) + " in " + std::to_string((int)std::lround(now - c.start)) + " s");
    child.reset();
    job_alerts(last_run["job"].get<std::string>(), *rc, now, rec.value("why", ""));
    if(*rc != 0 && *rc != 2) queue.clear();      // a failed job ends its chain
  }

  void supervise(double now) {
    if(supervise_argv.empty()) return;
    if(sup) {
      auto rc = sup->poll();
      if(!rc) {
        if(now - sup_start > 600) { log.warning("oca_supervise.sh still running after 600 s: killed"); runner.killpg(sup->pid, SIGKILL); sup_start = now; }
        return;
      }
      sup_last = json{{"start", sup_start}, {"end", now}, {"rc", *rc}};
      if(*rc != 0) log.warning("oca_supervise.sh rc " + std::to_string(*rc));
      sup.reset();
    }
    int64_t minute = (int64_t)std::floor(now / 60.0);
    if(stopping || minute == sup_minute) return;
    sup_minute = minute;
    try {
      Spawn sp;
      sp.argv = supervise_argv;
      sp.out_path = logs_dir + "/oca_supervise.log";
      sp.job = "supervise";
      sup = runner.spawn(sp);
      sup_start = now;
    } catch(const std::exception &e) { log.error(std::string("oca_supervise.sh could not start: ") + e.what()); }
  }

  void job_alerts(const std::string &job, int rc, double now, const std::string &) {
    std::string who = label.empty() ? name : label;
    if(rc == 0 || rc == 2) {
      int was = fails[job];
      fails[job] = 0;
      if(alerted.erase(job) && alert) {
        alert_due(files, "fail:" + job, "recovered", now, true);
        alert("OCA " + short_host() + " " + who + ": " + job + " ok again after " + std::to_string(was) + " failed runs");
        log.info("ALERT sent: " + job + " recovered");
      }
      return;
    }
    int n = ++fails[job];
    if(n < ALERT_FAILS || !alert) return;
    std::string reason = job + " failed " + std::to_string(n) + " times in a row (last rc " + std::to_string(rc) + ")";
    if(!alert_due(files, "fail:" + job, reason, now)) return;
    alerted.insert(job);
    alert("OCA " + short_host() + " " + who + ": " + reason + "; logs " + logs_dir);
    log.warning("ALERT sent: " + reason);   // WARNING: an ERROR line would make the process check warn
  }

  // the due slots: yesterday's and today's within catchup_min; of the trader's cycles only the newest, none from the
  // flatten to midnight; the flatten first
  std::vector<std::pair<Slot, std::string>> due_slots(double now) {
    int64_t n = (int64_t)std::floor(now);
    int64_t today = clock::oca_day(n);
    double grace = cfg.value("catchup_min", 5) * 60.0;
    std::vector<std::pair<Slot, std::string>> out;
    for(int64_t d : {today - 1, today}) {
      for(auto &s : slots_of(d)) {
        if((double)s.t > now || now - (double)s.t > grace) continue;   // the time first: no key string for most slots
        std::string key = s.tag + "@" + std::to_string(s.t);
        if(done.count(key)) continue;
        out.push_back({s, key});
      }
    }
    std::vector<std::pair<Slot, std::string>> cycles, rest;
    for(auto &x : out) (x.second.rfind("cycle@", 0) == 0 ? cycles : rest).push_back(x);
    // the newest cycle slot within the catch-up window already ran (a restart): no older one runs
    int64_t newest_cycle = INT64_MIN;
    for(int64_t d : {today - 1, today})
      for(auto &s : slots_of(d))
        if(s.tag == "cycle" && (double)s.t <= now && now - (double)s.t <= grace) newest_cycle = std::max(newest_cycle, s.t);
    if(newest_cycle != INT64_MIN && done.count("cycle@" + std::to_string(newest_cycle))) {
      for(auto &c : cycles) done.insert(c.second);
      cycles.clear();
    }
    clock::Local l = clock::to_et(n);
    bool after_flat = kind == "oca_trader_manager" && l.minute_of_day() >= clock::parse_hhmm(cfg.value("flatten_at", "23:55"));
    size_t keep = cycles.empty() ? 0 : (after_flat ? 0 : 1);
    for(size_t i = 0; i + keep < cycles.size(); i++) done.insert(cycles[i].second);
    if(keep) rest.push_back(cycles.back());
    std::stable_sort(rest.begin(), rest.end(), [](const std::pair<Slot, std::string> &a, const std::pair<Slot, std::string> &b) {
      int fa = a.second.rfind("flatten@", 0) == 0 ? 0 : 1, fb = b.second.rfind("flatten@", 0) == 0 ? 0 : 1;
      return fa != fb ? fa < fb : a.first.t < b.first.t;
    });
    return rest;
  }

  json next_slots(double now) {
    json nxt = json::array();
    int64_t today = clock::oca_day((int64_t)std::floor(now));
    for(int64_t d : {today, today + 1})
      for(auto &s : slots_of(d)) {
        if(nxt.size() >= 5) return nxt;
        if((double)s.t > now) nxt.push_back(json{{"job", s.jobs[0]}, {"at", (double)s.t}});
      }
    return nxt;
  }

  void write_state(double now) {
    json st{{"pid", getpid()}, {"started", started}, {"heartbeat", wall_now()}, {"paused", paused}, {"reason", reason},
            {"child", child ? json{{"job", child->job}, {"slot", child->slot}, {"start", child->start}, {"pid", child->proc->pid}} : json(nullptr)},
            {"last_run", last_run}, {"next", next_slots(now)}};
    if(!supervise_argv.empty()) st["supervise"] = json{{"running", sup != nullptr}, {"last", sup_last}};
    json body = st;
    body.erase("heartbeat");
    std::string key = body.dump();
    if(key == state_last && now - state_at < STATE_EVERY_SEC && now >= state_at) return;
    state_last = key;
    state_at = now;
    write_atomic(files.state, st.dump(1));
  }

  // the done slot keys older than two days go (no slot that old is ever due again); before 12/04 the set was cut to
  // the 5,000 keys that sort last at 20,000, which could drop a CIP slot run minutes ago (it sorts before
  // market_follow) and run its chain twice
  void prune_done(double now) {
    int64_t minute = (int64_t)std::floor(now / 60.0);
    if(minute == prune_minute) return;
    prune_minute = minute;
    double cutoff = now - 2 * 86400.0;
    for(auto it = done.begin(); it != done.end();) {
      size_t at = it->rfind('@');
      double t = at == std::string::npos ? now : std::atof(it->c_str() + at + 1);
      it = t < cutoff ? done.erase(it) : std::next(it);
    }
  }

  void step() {
    beat(files);
    hot_reload();
    controls();
    reap();
    double now = clk.now();
    supervise(now);
    bool trader = kind == "oca_trader_manager";
    for(auto &x : due_slots(now)) {
      const Slot &s = x.first;
      const std::string &key = x.second;
      if(child || !queue.empty()) {
        if(trader && key.rfind("cycle", 0) == 0) done.insert(key);   // a busy chain drops a cycle (the next comes soon)
        continue;
      }
      done.insert(key);
      if(paused && key.rfind("flatten", 0) != 0) {
        history(json{{"job", s.jobs[0]}, {"slot", (double)s.t}, {"skipped", "paused: " + reason}});
        continue;
      }
      if(trader && key.rfind("cycle", 0) == 0) {
        std::string pd = plan_day ? plan_day() : "";
        if(pd != clock::day_string(clock::oca_day((int64_t)std::floor(now)))) continue;   // no plan for today yet
      }
      std::string why = now - (double)s.t < 60 ? "schedule" : "catch-up";
      queue.clear();
      for(auto &j : s.jobs) queue.push_back({j, (double)s.t, why});
      break;
    }
    event_bus(now);
    if(!child && !queue.empty()) {
      Queued q = queue.front();
      queue.pop_front();
      try { launch(q.job, q.slot, q.why); }
      catch(const std::exception &e) { log.error(q.job + " could not start: " + e.what()); queue.clear(); }
    }
    prune_done(now);
    write_state(now);
    self_update(now);
  }

  int serve(volatile sig_atomic_t *term) {
    log.info("started (pid " + std::to_string(getpid()) + ", core " + (core.empty() ? "production" : core) + ")");
    while(true) {
      if(term && *term) stopping = true;
      if(stopping && !child) break;
      if(stopping) queue.clear();
      step();
      clk.sleep(1.0);
    }
    write_atomic(files.stopped, std::to_string((long long)wall_now()) + "\n");
    log.info("stopped");
    state_last.clear();                       // the last state is always written
    write_state(clk.now());
    return 0;
  }
};

// ---- the plan: the schedule on a fake clock with instant fake children (tests, and "what runs when") ----
struct FakeClock : Clock {
  double t;
  explicit FakeClock(double s) : t(s) {}
  double now() override { return t; }
  void sleep(double s) override { t += s; }
};
struct FakeChild : Child {
  double end;
  int rc;
  FakeClock *clk;
  std::optional<int> poll() override { if(clk->t >= end) return rc; return std::nullopt; }
};
struct FakeRunner : Runner {
  FakeClock *clk;
  double run_sec;
  std::vector<std::pair<double, std::string>> started;
  long next_pid = 1000;
  std::function<int(const std::string &)> rc_of;   // a job's exit code (none: 0)
  std::shared_ptr<Child> spawn(const Spawn &s) override {
    auto c = std::make_shared<FakeChild>();
    c->pid = next_pid++; c->end = clk->t + run_sec; c->rc = rc_of ? rc_of(s.job) : 0; c->clk = clk;
    started.push_back({clk->t, s.job});
    (void)s;
    return c;
  }
  void killpg(long, int) override {}
};

}  // namespace mgr
}  // namespace oca

#endif  // __OCA_MANAGERS_MANAGER_H__
