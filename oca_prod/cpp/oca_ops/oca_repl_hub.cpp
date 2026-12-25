/*
Copyright (c) 2022-2026 DataReel Software Development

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
// oca_repl_hub: OCA's database replication, DataReel 7.4 gxObjRepl, one node per host (11/20/2026; personal: "we need
// the DRLB MUX to add OCA replication to its DBs"; plan claude_code_docs OSA_OCA_REPL_MUX_PLAN_20261120.md). The
// OSA design (osa_prod cpp/osa_oodb/osa_repl_hub.cpp) sized for OCA's small day stores:
//
//   oca_repl_hub primary [--data DIR] [--once] [--heartbeat SECS] [--retry-max SECS]
//       owns the workstation node <db>/objrepl/hub (objrepl.conf names the copy, e.g. 127.0.0.1:5102 through the
//       DRLB MUX). Every pass it reads each listed database's committed days (read only, the seqlock) and puts each
//       day whose commit generation changed as one object, "NAME-days" id yyyymmdd: the day's text export (the
//       master copy), gzipped. One commit a day; the stream goes on port 2073 inside the DRLB tunnel.
//   oca_repl_hub copy --root DIR --conf FILE --into DIR [--once] [--retry-max SECS]
//       the standby node (listens on the conf's address, 127.0.0.1:5102 behind the DRLB demux). Each day object
//       whose text changed is imported into a stage folder with the database's own import and swapped in
//       (INTO/NAME/oodb/YYYY/MM/DD); a day that will not import is tried again next pass, never skipped.
//   oca_repl_hub export DB DAY [--data DIR | --into DIR]     the day's export text (stdout), for the checks
//
// Databases: the db/NAME of ~/oca_data/flags/replicate that have an oodb/ folder (cip, forecast, journal, learn,
// market, news, news_learn, realtime, settings). Only objects over the wire; every index is built on the standby
// by the import. Exit 0, 2 setup errors (or a copy whose listener would not come back), 64 bad options.
//
// Reconnects (11/28/2026; the same failure 11/21 and 11/28: after the DRLB tunnel dropped, the primary sat on a
// CLOSE-WAIT socket to 127.0.0.1:5102 and never reconnected until it was restarted). gxObjRepl reconnects only inside
// Pump(), and the primary used to Pump() only when it had put a day or the copy was behind, so a link that dropped
// while in sync stayed dead (and objrepl.status said "streaming") until the next day's put. Now:
//   - the primary Pump()s at least every --heartbeat seconds (default 30, kept under idle-timeout / 2, so the
//     connection is reused and checked with an F_EPOCH exchange; the copy's "no frame in 120 s" drops stop too);
//     a dead link is dropped and connected again on that Pump();
//   - a Pump() that does not reach the copy (or makes no progress while the copy is behind) is retried with
//     exponential backoff, 5 s doubling to --retry-max (default 300); puts go on meanwhile (commits are durable in
//     the outbox) and the first good Pump() sends everything;
//   - the link going down and coming back is logged, and oca_repl_hub.status gains link / fail_streak / next_try /
//     last_ok / reconnects;
//   - the copy's Serve() thread is started again with backoff when it returns with an error (it used to log once
//     and leave the hub running without a listener); after 6 failures in a row the copy exits 2 so cron opens a
//     fresh node.
// ----------------------------------------------------------- //
#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#include <atomic>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "gxobjrepl.h"
#include "market_objects.h"
#include "ocadb_export.h"
#include "spec_classes.h"

namespace fs = std::filesystem;

static volatile sig_atomic_t g_stop = 0;
static void on_signal(int) { g_stop = 1; }

static void logm(const std::string &m) {
  char w[32];
  time_t t = time(nullptr);
  strftime(w, sizeof(w), "%F %T", localtime(&t));
  fprintf(stderr, "%s oca_repl_hub: %s\n", w, m.c_str());
}

static bool load_conf(const std::string &path, datareel::gxObjReplConfig &cfg, std::string &why) {
  std::ifstream in(path);
  if(!in) { why = path + ": cannot read"; return false; }
  std::string line; int no = 0;
  while(std::getline(in, line)) {
    no++;
    size_t h = line.find('#');
    if(h != std::string::npos) line.erase(h);
    std::istringstream ss(line);
    std::string k, v, w;
    if(!(ss >> k)) continue;
    std::getline(ss, v);
    size_t a = v.find_first_not_of(" \t"), e = v.find_last_not_of(" \t\r");
    v = a == std::string::npos ? "" : v.substr(a, e - a + 1);
    if(!cfg.Set(k, v, &w)) { why = path + " line " + std::to_string(no) + ": " + w; return false; }
  }
  return true;
}

static void write_atomic(const std::string &path, const std::string &body) {
  std::string t = path + ".tmp";
  int fd = ::open(t.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if(fd < 0) return;
  bool ok = ::write(fd, body.data(), body.size()) == (ssize_t)body.size() && fsync(fd) == 0;
  ::close(fd);
  if(ok) std::rename(t.c_str(), path.c_str());
}

// objrepl.conf read again with no restart (owner 12/23/2026: "no restart"): each pass compares the file's identity
// (inode, size, mtime); a changed file that loads cleanly ends the run and main opens the node again on it (a bad one
// is logged once and the node keeps the last good conf)
static std::atomic<bool> g_reopen{false};
static std::string file_sig(const std::string &p) {
  struct stat sb;
  if(stat(p.c_str(), &sb) != 0) return "";
  return std::to_string((unsigned long long)sb.st_ino) + "/" + std::to_string((long long)sb.st_size) + "/" +
         std::to_string((long long)sb.st_mtim.tv_sec) + "." + std::to_string((long long)sb.st_mtim.tv_nsec);
}
static bool conf_changed(const std::string &conf, std::string &sig) {
  std::string now = file_sig(conf);
  if(now.empty() || now == sig) return false;
  sig = now;
  datareel::gxObjReplConfig c;
  std::string why;
  if(!load_conf(conf, c, why)) { logm(conf + " changed but does not load (" + why + "): the last good conf stays"); return false; }
  logm(conf + " changed: opening the node again on it");
  g_reopen = true;
  return true;
}

// ---- the databases and their class tables ----
static const std::vector<std::string> &all_dbs() {
  static std::vector<std::string> v = {"cip", "forecast", "journal", "learn", "market", "news", "news_learn", "realtime", "settings"};
  return v;
}
static const ocadb::ClassTable &table_of(const std::string &db) {
  static std::map<std::string, ocadb::ClassTable> t;
  auto it = t.find(db);
  if(it != t.end()) return it->second;
  if(db == "market") return ocamarket::classes();
  return t.emplace(db, ocadb::generic_table(ocadb::spec_classes(), db)).first->second;
}
static std::set<std::string> replicate_list(const std::string &data) {
  std::set<std::string> out;
  std::ifstream in(data + "/flags/replicate");
  std::string line;
  while(std::getline(in, line)) {
    size_t h = line.find('#');
    if(h != std::string::npos) line.erase(h);
    std::istringstream ss(line);
    std::string p;
    if(!(ss >> p) || p.rfind("db/", 0) != 0) continue;
    std::string name = p.substr(3);
    if(std::find(all_dbs().begin(), all_dbs().end(), name) != all_dbs().end()) out.insert(name);
  }
  return out;
}
static std::vector<std::string> store_days(const std::string &root) {
  std::vector<std::string> out;
  std::error_code ec;
  for(auto &y : fs::directory_iterator(root, ec)) {
    if(!y.is_directory() || y.path().filename().string().size() != 4) continue;
    for(auto &m : fs::directory_iterator(y.path(), ec))
      for(auto &d : fs::directory_iterator(m.path(), ec)) {
        std::string day = y.path().filename().string() + "-" + m.path().filename().string() + "-" + d.path().filename().string();
        if(day.size() == 10 && fs::exists(d.path() / "commit.bin")) out.push_back(day);
      }
  }
  std::sort(out.begin(), out.end());
  return out;
}
static uint32_t ymd(const std::string &d) { return (uint32_t)std::stoul(d.substr(0, 4) + d.substr(5, 2) + d.substr(8, 2)); }
static std::string ymd_text(uint32_t v) {
  char b[16];
  snprintf(b, sizeof b, "%04u-%02u-%02u", v / 10000, v / 100 % 100, v % 100);
  return b;
}

// the day's export text from a store root (false and why: no day, or the writer kept it busy)
static bool export_of(const std::string &db, const std::string &root, const std::string &day, std::string &text,
                      uint64_t &gen, std::string &why) {
  ocadb::DayStore st(table_of(db));
  if(!st.open(ocadb::day_dir(root, day), day, false)) { why = "no day"; return false; }
  bool ok = st.consistent([&]() { text = ocadb::export_text(st); gen = st.commit->generation; });
  if(!ok) { why = "the writer kept the day busy"; return false; }
  return true;
}

// ---- the day object: "OCD1" u32 day u32 text bytes u64 FNV-64 of the text, then the zlib-compressed text ----
static const uint32_t DAY_MAGIC = 0x3144434fu;   // "OCD1"
static std::string encode_day(uint32_t day, const std::string &text) {
  uLongf n = compressBound((uLong)text.size());
  std::string z(n, '\0');
  if(compress2((Bytef *)&z[0], &n, (const Bytef *)text.data(), (uLong)text.size(), 6) != Z_OK) return "";
  z.resize(n);
  std::string b(20, '\0');
  uint32_t len = (uint32_t)text.size();
  uint64_t h = ocadb::fnv64(text);
  memcpy(&b[0], &DAY_MAGIC, 4); memcpy(&b[4], &day, 4); memcpy(&b[8], &len, 4); memcpy(&b[12], &h, 8);
  return b + z;
}
static bool decode_day(const std::vector<unsigned char> &b, uint32_t &day, uint64_t &hash, std::string &text) {
  if(b.size() < 20) return false;
  uint32_t m, len;
  memcpy(&m, &b[0], 4); memcpy(&day, &b[4], 4); memcpy(&len, &b[8], 4); memcpy(&hash, &b[12], 8);
  if(m != DAY_MAGIC) return false;
  // a damaged or hostile object must not make us allocate its claimed size: a day's export is far under 512 MB, and
  // zlib expands at most about 1032 to 1, so the claim must fit the compressed bytes too (security review S10)
  const uint64_t MAX_DAY_TEXT = 512ull << 20;
  if(len > MAX_DAY_TEXT || (uint64_t)len > (uint64_t)(b.size() - 20) * 1032 + 64) return false;
  text.assign(len, '\0');
  uLongf n = len;
  if(len && uncompress((Bytef *)&text[0], &n, b.data() + 20, (uLong)(b.size() - 20)) != Z_OK) return false;
  return n == len && ocadb::fnv64(text) == hash;
}

// ---- primary ----
// the retry delay after FAILS failed Pump()s in a row: 5 s doubling, at most MAXS
static int backoff_secs(unsigned fails, int maxs) {
  if(!fails) return 0;
  long d = 5;
  for(unsigned i = 1; i < fails && d < maxs; i++) d *= 2;
  return (int)(d < maxs ? d : maxs);
}

static int run_primary(const std::string &data, bool once, int heartbeat, int retry_max) {
  std::string db = data + "/db", root = db + "/objrepl/hub", conf = root + "/objrepl.conf";
  datareel::gxObjReplConfig cfg;
  std::string why;
  std::string conf_sig = file_sig(conf);
  if(!load_conf(conf, cfg, why)) { logm(why); return 2; }
  if(cfg.copy.empty()) { logm(conf + " names no copy"); return 2; }
  if(cfg.name.empty() || cfg.name == "node") cfg.name = "oca-hub";
  cfg.log = [](const std::string &m) { logm(m); };
  datareel::gxObjRepl node;
  if(node.Open(root, cfg, datareel::gxObjRepl::PRIMARY) != 0) { logm("open " + root + ": " + node.Error()); return 2; }
  std::string statef = root + "/sent.json";
  std::map<std::string, std::string> sent;           // NAME/day -> "inode/generation"
  { std::ifstream in(statef); std::string k, v; while(in >> k >> v) sent[k] = v; }
  // the heartbeat must reuse the connection: gxObjRepl drops one idle past idle-timeout / 2 and connects again
  if(cfg.idle_timeout > 0 && heartbeat > cfg.idle_timeout / 2 - 5) heartbeat = cfg.idle_timeout / 2 - 5;
  if(heartbeat < 5) heartbeat = 5;
  if(retry_max < 5) retry_max = 5;
  logm("primary: " + root + " -> " + cfg.copy + " (heartbeat " + std::to_string(heartbeat) + " s, retry up to " +
       std::to_string(retry_max) + " s)");
  unsigned long long puts = 0, errors = 0, reconnects = 0;
  std::set<std::string> opened;
  time_t last_status = 0, last_pump = 0, next_try = 0, last_ok = 0, down_since = 0;
  unsigned fails = 0;
  bool link_up = false, ever_up = false;
  int last_rc = -9;
  // one Pump() with the retry bookkeeping. rc 0: the copy has every commit; 1 with copy_applied moved: progress
  // (more to send next pass); anything else is a failed try
  auto pump = [&](time_t now) {
    uint64_t before = node.CopyApplied();
    int rc = node.Pump();
    last_pump = now;
    bool good = rc == 0 || (rc == 1 && node.CopyApplied() > before);
    if(good) {
      if(!link_up) {
        if(ever_up) { reconnects++; logm("copy " + cfg.copy + " reached again after " + std::to_string(fails) + " failed tries (" +
                                         std::to_string((long long)(now - down_since)) + " s down), applied " + std::to_string(node.CopyApplied()) +
                                         " of " + std::to_string(node.LastSeq())); }
        else logm("copy " + cfg.copy + " reached, applied " + std::to_string(node.CopyApplied()) + " of " + std::to_string(node.LastSeq()));
      }
      link_up = ever_up = true;
      fails = 0;
      next_try = 0;
      last_ok = now;
    } else {
      if(link_up || !fails) down_since = now;
      link_up = false;
      fails++;
      int d = backoff_secs(fails, retry_max);
      next_try = now + d;
      // the first failure, tries 2, 4, 8 ... and every 12th (an hour apart at 300 s)
      if(fails == 1 || (fails & (fails - 1)) == 0 || fails % 12 == 0)
        logm("copy " + cfg.copy + (rc == 3 ? " refused the stream (see the alarm)" : rc == 1 ? " not reached" : " pump failed: " + node.Error()) +
             ": try " + std::to_string(fails) + ", next in " + std::to_string(d) + " s (last_seq " + std::to_string(node.LastSeq()) +
             ", copy_applied " + std::to_string(node.CopyApplied()) + ")");
    }
    last_rc = rc;
  };
  while(!g_stop) {
    bool any = false;
    for(auto &name : replicate_list(data)) {
      std::string sroot = db + "/" + name + "/oodb";
      for(auto &day : store_days(sroot)) {
        if(g_stop) break;
        struct stat sb;
        std::string cb = ocadb::day_dir(sroot, day) + "/commit.bin";
        if(stat(cb.c_str(), &sb) != 0) continue;
        // quick: the store's identity and last change (a day made again gets a new commit.bin; every commit writes
        // it); only then the export, and the day goes only when its text changed
        std::string quick = std::to_string((unsigned long long)sb.st_ino) + "/" + std::to_string((long long)sb.st_mtim.tv_sec) +
                            "." + std::to_string((long long)sb.st_mtim.tv_nsec);
        std::string &was = sent[name + "/" + day];
        size_t hp = was.rfind('/');
        if(!was.empty() && hp != std::string::npos && was.substr(0, hp) == quick) continue;
        std::string text, w;
        uint64_t gen = 0;
        if(!export_of(name, sroot, day, text, gen, w)) { if(w != "no day") { logm(name + " " + day + ": " + w); } continue; }
        if(gen & 1) continue;
        std::string hash = std::to_string((unsigned long long)ocadb::fnv64(text)), key = quick + "/" + hash;
        if(!was.empty() && hp != std::string::npos && was.substr(hp + 1) == hash) { was = key; any = true; continue; }
        std::string b = encode_day(ymd(day), text);
        if(b.empty()) { logm(name + " " + day + ": compress failed"); errors++; continue; }
        if(!opened.count(name) && node.OpenDatabase(name + "-days") != 0) { logm("open database " + name + "-days: " + node.Error()); errors++; continue; }
        opened.insert(name);
        if(node.Begin() != 0 || node.Put(name + "-days", ymd(day), b.data(), (uint32_t)b.size()) != 0 || node.Commit() != 0) {
          logm(name + " " + day + ": " + node.Error() + " (again next pass)");
          node.Rollback();
          errors++;
          continue;
        }
        was = key;
        puts++;
        any = true;
      }
    }
    if(any) {
      std::string body;
      for(auto &kv : sent) body += kv.first + " " + kv.second + "\n";
      write_atomic(statef, body);
    }
    time_t now = time(nullptr);
    // pump when there is something to send or the heartbeat is due, but never before a failed try's backoff ends
    bool want = any || node.LastSeq() > node.CopyApplied() || now - last_pump >= heartbeat;
    if(!once && !g_stop && want && now >= next_try) pump(now);
    if(now - last_status >= 5 || once) {
      last_status = now;
      std::ostringstream st;
      st << "role primary\npid " << getpid() << "\ncopy " << cfg.copy << "\nputs " << puts << "\nerrors " << errors
         << "\nlast_seq " << node.LastSeq() << "\ncopy_applied " << node.CopyApplied() << "\nlink " << (link_up ? "up" : "down")
         << "\nfail_streak " << fails << "\nnext_try " << next_try << "\nlast_ok " << last_ok << "\nlast_pump_rc " << last_rc
         << "\nreconnects " << reconnects << "\ntime " << now << "\n";
      write_atomic(root + "/oca_repl_hub.status", st.str());
    }
    if(once) { node.Drain(30); break; }
    if(conf_changed(conf, conf_sig)) break;              // the outbox keeps every commit for the new node
    for(int i = 0; i < 50 && !g_stop; i++) usleep(100000);
  }
  node.Close();
  logm("primary stopped");
  return errors && once ? 1 : 0;
}

// ---- copy ----
static bool swap_in(const std::string &stage, const std::string &dst, std::string &why) {
  std::error_code ec;
  fs::create_directories(fs::path(dst).parent_path(), ec);
  std::string old = dst + ".old";
  fs::remove_all(old, ec);
  if(fs::exists(dst)) { fs::rename(dst, old, ec); if(ec) { why = ec.message(); return false; } }
  fs::rename(stage, dst, ec);
  if(ec) { why = ec.message(); fs::rename(old, dst, ec); return false; }
  fs::remove_all(old, ec);
  return true;
}
static bool apply_day(const std::string &db, const std::string &into, const std::string &day, const std::string &text, std::string &why) {
  std::string dst = ocadb::day_dir(into + "/" + db + "/oodb", day), stage = dst + ".repl";
  std::error_code ec;
  fs::remove_all(stage, ec);
  {
    ocadb::DayStore st(table_of(db));
    if(!st.open(stage, day, true)) { why = "cannot create " + stage; return false; }
    why = ocadb::import_text(st, text);
    st.close();
    if(!why.empty()) { fs::remove_all(stage, ec); return false; }
  }
  return swap_in(stage, dst, why);
}
static int run_copy(const std::string &root, const std::string &conf, const std::string &into, bool once, int retry_max) {
  datareel::gxObjReplConfig cfg;
  std::string why;
  std::string conf_sig = file_sig(conf);
  if(!load_conf(conf, cfg, why)) { logm(why); return 2; }
  cfg.log = [](const std::string &m) { logm(m); };
  datareel::gxObjRepl node;
  if(node.Open(root, cfg, datareel::gxObjRepl::COPY) != 0) { logm("open " + root + ": " + node.Error()); return 2; }
  if(retry_max < 5) retry_max = 5;
  // Serve() returns only for Stop()/Close() (0) or an error (cannot listen, a reopen after a rollback failed): it is
  // started again with backoff; after 6 failures in a row the hub gives up (exit 2) and cron opens a fresh node
  std::atomic<int> serve_dead{0};
  std::thread serve;
  if(!once) serve = std::thread([&] {
    unsigned fails = 0;
    while(!g_stop) {
      time_t t0 = time(nullptr);
      int rc = node.Serve();
      if(g_stop || rc == 0) break;
      if(time(nullptr) - t0 > 600) fails = 0;                // it served a while: a new failure streak
      fails++;
      int d = backoff_secs(fails, retry_max);
      logm("serve: " + node.Error() + ": try " + std::to_string(fails) + (fails >= 6 ? ", giving up (cron opens the node again)" : ", again in " + std::to_string(d) + " s"));
      if(fails >= 6) { serve_dead = 1; break; }
      for(int i = 0; i < d * 10 && !g_stop; i++) usleep(100000);
    }
  });
  std::string statef = into + "/applied.txt";
  std::map<std::string, uint64_t> applied;           // NAME/day -> text hash
  { std::ifstream in(statef); std::string k; uint64_t v; while(in >> k >> v) applied[k] = v; }
  logm("copy: " + root + " -> " + into);
  unsigned long long imports = 0, failures = 0;
  time_t last_status = 0;
  while(!g_stop && !serve_dead) {
    bool changed = false;
    if(!node.InSnapshot())
      for(auto &d : node.Databases()) {
        if(d.size() < 6 || d.compare(d.size() - 5, 5, "-days") != 0) continue;
        std::string name = d.substr(0, d.size() - 5);
        if(std::find(all_dbs().begin(), all_dbs().end(), name) == all_dbs().end()) continue;
        for(uint64_t id : node.Ids(d)) {
          std::vector<unsigned char> b;
          if(node.Get(d, id, b) != 0) continue;
          uint32_t dn; uint64_t h; std::string text;
          if(!decode_day(b, dn, h, text)) { logm(d + " " + std::to_string(id) + ": unreadable"); continue; }
          std::string day = ymd_text(dn), key = name + "/" + day, w;
          if(applied.count(key) && applied[key] == h) continue;
          if(!apply_day(name, into, day, text, w)) { logm(name + " " + day + ": " + w + " (again next pass)"); failures++; continue; }
          applied[key] = h;
          imports++;
          changed = true;
        }
      }
    if(changed) {
      std::string body;
      for(auto &kv : applied) body += kv.first + " " + std::to_string((unsigned long long)kv.second) + "\n";
      write_atomic(statef, body);
    }
    time_t now = time(nullptr);
    if(now - last_status >= 5) {
      last_status = now;
      std::ostringstream st;
      st << "role copy\npid " << getpid() << "\nimports " << imports << "\nfailures " << failures << "\napplied_seq "
         << node.AppliedSeq() << "\ntime " << now << "\n";
      write_atomic(into + "/oca_repl_hub.status", st.str());
    }
    if(once) break;
    if(conf_changed(conf, conf_sig)) break;
    for(int i = 0; i < 50 && !g_stop; i++) usleep(100000);
  }
  if(serve.joinable()) { node.Close(); serve.join(); } else node.Close();
  logm(serve_dead ? "copy stopped: the listener would not come back" : "copy stopped");
  return serve_dead ? 2 : 0;
}

static void usage() {
  std::cerr << "oca_repl_hub primary [--data DIR] [--once] [--heartbeat SECS] [--retry-max SECS]\n"
               "oca_repl_hub copy --root DIR --conf FILE --into DIR [--once] [--retry-max SECS]\n"
               "oca_repl_hub export DB DAY [--data DIR | --into DIR]\n";
}

int main(int argc, char **argv) {
  if(!getenv("TZ")) setenv("TZ", "UTC", 1);
  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
  signal(SIGPIPE, SIG_IGN);
  if(argc < 2) { usage(); return 64; }
  std::string mode = argv[1], data, root, conf, into;
  const char *e = getenv("OCA_DATA");
  data = e && *e ? e : std::string(getenv("HOME") ? getenv("HOME") : ".") + "/oca_data";
  bool once = false;
  int heartbeat = 30, retry_max = 300;
  std::vector<std::string> pos;
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() { return i + 1 < argc ? std::string(argv[++i]) : std::string(); };
    if(a == "--data") data = val();
    else if(a == "--root") root = val();
    else if(a == "--conf") conf = val();
    else if(a == "--into") into = val();
    else if(a == "--once") once = true;
    else if(a == "--heartbeat" || a == "--retry-max") {
      std::string v = val();
      char *end = nullptr;
      long n = v.empty() ? -1 : strtol(v.c_str(), &end, 10);
      if(n <= 0 || n > 86400 || (end && *end)) { usage(); return 64; }
      (a == "--heartbeat" ? heartbeat : retry_max) = (int)n;
    }
    else if(a.rfind("--", 0) == 0) { usage(); return 64; }
    else pos.push_back(a);
  }
  if(mode == "primary") {
    int rc;
    do { g_reopen = false; rc = run_primary(data, once, heartbeat, retry_max); } while(g_reopen && !g_stop && rc == 0);
    return rc;
  }
  if(mode == "copy") {
    if(root.empty() || conf.empty() || into.empty()) { usage(); return 64; }
    int rc;
    do { g_reopen = false; rc = run_copy(root, conf, into, once, retry_max); } while(g_reopen && !g_stop && rc == 0);
    return rc;
  }
  if(mode == "export") {
    if(pos.size() != 2) { usage(); return 64; }
    std::string sroot = into.empty() ? data + "/db/" + pos[0] + "/oodb" : into + "/" + pos[0] + "/oodb", text, why;
    uint64_t gen;
    if(!export_of(pos[0], sroot, pos[1], text, gen, why)) { std::cerr << "oca_repl_hub: " << pos[0] << " " << pos[1] << ": " << why << "\n"; return 1; }
    std::cout << text;
    return 0;
  }
  usage();
  return 64;
}
