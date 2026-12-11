// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/18/2026
// Date Last Modified: 11/18/2026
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
// oca_selftest: checks that the vendored DataReel 7.5.2 and the OCA common layer work on this node, before any
// oca_prod program runs (the first thing to run on a new node, such as the future OCA AWS VM).
//
//   oca_selftest [--cases FILE] [scratch_dir]   (default scratch: a new folder under $TMPDIR or /tmp, removed at
//                                               the end; default cases: the clock_cases.txt of the source tree)
//
// 1. gxDatabase: create a file, allocate and write a record, close, reopen read only, read it back.
// 2. gxBtree: insert 1,000 keys, find every one, walk them in order.
// 3. gxVectorIndex: 500 vectors of 16 floats; Exact() returns a stored vector as its own nearest neighbor, and
//    Search() (the graph) agrees with Exact() on the top result.
// 4. oca_clock.h: every golden case in clock_cases.txt (US Eastern time, the OCA trading day, the weekend, the
//    hour of week and the session, as open_crypto's Python gives them), plus the flatten instant.
// 5. oca_env.h: an oca.env file is read, and the process environment wins over it.
// Prints one line per check; exit 0 when all pass, 1 otherwise.
// ----------------------------------------------------------- //

#include "gxdlcode.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "gxbtree.h"
#include "gxdbase.h"
#include "gxvindex.h"

#include "oca_clock.h"
#include "oca_env.h"

namespace fs = std::filesystem;

static int failures = 0;
static void check(bool ok, const std::string &what) {
  std::cout << (ok ? "ok   " : "FAIL ") << what << "\n";
  if(!ok) failures++;
}

// A fixed 16-byte name key for the B-tree check
const BtreeNodeOrder_t KeyOrder = 16;
const int KeyNameSize = 16;
class NameKey : public DatabaseKeyB {
public:
  NameKey() : DatabaseKeyB((char *)name) { memset(name, 0, sizeof(name)); }
  explicit NameKey(const char *s) : DatabaseKeyB((char *)name) { set(s); }
  void set(const char *s) {
    memset(name, 0, sizeof(name));
    strncpy(name, s, KeyNameSize - 1);
  }
  size_t KeySize() { return sizeof(name); }
  int operator==(const DatabaseKeyB &key) const {
    return strncmp(name, ((const NameKey &)key).name, KeyNameSize) == 0;
  }
  int operator>(const DatabaseKeyB &key) const {
    return strncmp(name, ((const NameKey &)key).name, KeyNameSize) > 0;
  }
  int CompareKey(const DatabaseKeyB &key) const {
    return strncmp(name, ((const NameKey &)key).name, KeyNameSize);
  }
  char name[KeyNameSize];
};

static void database_check(const fs::path &dir) {
  std::string fname = (dir / "selftest.gxd").string();
  const char rec[] = "oca_prod selftest record";
  FAU_t addr = 0;
  {
    gxDatabase db;
    check(db.Create(fname.c_str()) == gxDBASE_NO_ERROR, "gxDatabase create");
    addr = db.Alloc(sizeof(rec));
    check(addr > 0, "gxDatabase alloc");
    check(db.Write(rec, sizeof(rec), addr) == gxDBASE_NO_ERROR, "gxDatabase write");
    check(db.Close() == gxDBASE_NO_ERROR, "gxDatabase close");
  }
  gxDatabase db;
  check(db.Open(fname.c_str(), gxDBASE_READONLY) == gxDBASE_NO_ERROR, "gxDatabase reopen read only");
  char back[sizeof(rec)] = {0};
  check(db.Read(back, sizeof(back), addr) == gxDBASE_NO_ERROR && memcmp(back, rec, sizeof(rec)) == 0,
        "gxDatabase read back the record");
  db.Close();
}

static void btree_check(const fs::path &dir) {
  std::string fname = (dir / "selftest.btx").string();
  NameKey key, compare_key;
  gxBtree btx(key, KeyOrder);
  btx.Create(fname.c_str());
  check(btx.gxDatabasePtr()->GetDatabaseError() == gxDBASE_NO_ERROR, "gxBtree create");
  const int n = 1000;
  char buf[KeyNameSize];
  int inserted = 0, found = 0;
  for(int i = 0; i < n; i++) {
    snprintf(buf, sizeof(buf), "key%06d", (i * 7919) % n);   // out of order
    key.set(buf);
    if(btx.Insert(key, compare_key)) inserted++;
  }
  check(inserted == n, "gxBtree insert 1000 keys");
  for(int i = 0; i < n; i++) {
    snprintf(buf, sizeof(buf), "key%06d", i);
    key.set(buf);
    if(btx.Find(key, compare_key)) found++;
  }
  check(found == n, "gxBtree find every key");
  int walked = 0, ordered = 1;
  std::string prev;
  if(btx.FindFirst(key)) {
    do {
      std::string cur(key.name);
      if(!prev.empty() && cur <= prev) ordered = 0;
      prev = cur;
      walked++;
    } while(btx.FindNext(key, compare_key));
  }
  check(walked == n && ordered, "gxBtree walks the keys in order");
  btx.Close();
}

static void vector_check(const fs::path &dir) {
  std::string fname = (dir / "selftest.vix").string();
  const unsigned dim = 16, n = 500;
  std::mt19937 rng(20261117);
  std::uniform_real_distribution<float> u(-1.0f, 1.0f);
  std::vector<float> vecs(n * dim);
  for(auto &v : vecs) v = u(rng);
  gxVectorIndex vix;
  check(vix.Create(fname.c_str(), dim, gxvFLOAT32, gxvL2, 16, "oca/selftest/v1") == gxv_NO_ERROR,
        "gxVectorIndex create (dim 16, L2)");
  unsigned ins = 0;
  for(unsigned i = 0; i < n; i++)
    if(vix.Insert((long long)(i + 1), &vecs[i * dim]) == gxv_NO_ERROR) ins++;
  check(ins == n && vix.Count() == n, "gxVectorIndex insert 500 vectors");
  unsigned self_hits = 0, agree = 0;
  for(unsigned i = 0; i < n; i += 25) {
    std::vector<gxvResult> exact, approx;
    if(vix.Exact(&vecs[i * dim], 3, exact) == gxv_NO_ERROR && !exact.empty() && exact[0].id == (long long)(i + 1))
      self_hits++;
    if(vix.Search(&vecs[i * dim], 3, approx, 64) == gxv_NO_ERROR && !approx.empty() && !exact.empty() &&
       approx[0].id == exact[0].id)
      agree++;
  }
  check(self_hits == n / 25, "gxVectorIndex Exact() finds each stored vector first");
  check(agree == n / 25, "gxVectorIndex Search() agrees with Exact() on the top result");
  check(vix.Close() == gxv_NO_ERROR, "gxVectorIndex close");
  gxVectorIndex again;
  check(again.Open(fname.c_str(), gxDBASE_READONLY, "oca/selftest/v1") == gxv_NO_ERROR && again.Count() == n,
        "gxVectorIndex reopen read only with the same spec");
  again.Close();
}


static void clock_check(const std::string &cases) {
  namespace c = oca::clock;
  std::ifstream in(cases);
  check((bool)in, "clock cases file " + cases);
  if(!in) return;
  std::string line;
  int n = 0, bad = 0;
  while(std::getline(in, line)) {
    if(line.empty() || line[0] == '#') continue;
    std::istringstream ss(line);
    long long utc;
    std::string iso, day, label, session;
    int weekend, how;
    if(!(ss >> utc >> iso >> day >> label >> weekend >> how >> session)) { bad++; continue; }
    for(auto &ch : session) if(ch == '_') ch = ' ';
    n++;
    c::Local t = c::to_et(utc);
    c::TradingDay td = c::plan_day(utc);
    std::string got_session = c::primary_session(utc);
    bool ok = t.stamp() == iso && td.day == day && td.label == label && (int)td.weekend == weekend &&
              c::hour_of_week(utc) == how && got_session == session;
    if(!ok) {
      if(bad < 5)
        std::cout << "     case " << utc << ": want " << iso << " " << day << " " << label << " " << weekend << " " << how
                  << " " << session << ", got " << t.stamp() << " " << td.day << " " << td.label << " " << td.weekend << " "
                  << c::hour_of_week(utc) << " " << got_session << "\n";
      bad++;
    }
  }
  check(n > 0 && bad == 0, "oca_clock matches the Python clock on " + std::to_string(n) + " golden cases");
  // the flatten of 2026-11-18 (EST) is 23:55 ET = 04:55 UTC on 11/19; 2026-07-04 (EDT) is 03:55 UTC on 07/05
  check(c::flatten_at(c::days_from_civil(2026, 11, 18)) == 1795064100LL,
        "flatten_at 2026-11-18 23:55 EST");
  check(c::flatten_at(c::days_from_civil(2026, 7, 4)) == c::et_to_utc(2026, 7, 4, 23, 55) &&
        c::to_et(c::et_to_utc(2026, 7, 4, 23, 55)).stamp() == "2026-07-04T23:55:00-04:00",
        "et_to_utc round trip in EDT");
  // oca_public python/oca_common/tests/test_clock.py, the shared day-rule cases
  struct PlanCase { long long utc; const char *flatten, *day, *label; bool weekend; };
  const PlanCase plan_cases[] = {
      {1795003200LL, "23:55", "2026-11-18", "today", false},     // 2026-11-18 12:00 UTC
      {1795064040LL, "23:55", "2026-11-18", "today", false},                 // 23:54 ET Wed = 04:54 UTC Thu
      {1795064100LL, "23:55", "2026-11-19", "tomorrow", false},              // 23:55 ET Wed -> tomorrow
      {1795236960LL, "23:55", "2026-11-21", "tomorrow", true},               // Fri 23:56 ET -> Saturday
      {1782963000LL, "23:00", "2026-07-02", "tomorrow", false},              // 23:30 EDT 7/1, flatten 23:00
  };
  int plan_ok = 0;
  for(const auto &pc : plan_cases) {
    c::TradingDay td = c::plan_day(pc.utc, c::parse_hhmm(pc.flatten));
    if(td.day == pc.day && td.label == pc.label && td.weekend == pc.weekend) plan_ok++;
    else std::cout << "     plan case " << pc.utc << ": got " << td.day << " " << td.label << " " << td.weekend << "\n";
  }
  check(plan_ok == (int)(sizeof(plan_cases) / sizeof(plan_cases[0])), "plan_day: the shared oca_public cases");
  check(c::day_string(c::oca_day(1795057200LL)) == "2026-11-18" && c::day_string(c::oca_day(1795068000LL)) == "2026-11-19",
        "oca_day is the US Eastern day (03:00 UTC 11/19 = 11/18, 06:00 UTC = 11/19)");
  int bounds_ok = 0;
  for(auto dh : {std::pair<int64_t, int>{c::days_from_civil(2026, 11, 18), 24}, {c::days_from_civil(2026, 11, 1), 25},
                 {c::days_from_civil(2026, 3, 8), 23}}) {
    int64_t a, b;
    c::day_bounds(dh.first, a, b);
    if(b - a == dh.second * 3600LL) bounds_ok++;
  }
  check(bounds_ok == 3, "day_bounds: 24, 25 and 23 hour days");
  check(c::stamp(1795053605LL) == "2026-11-18T21:00:05-05:00", "stamp 2026-11-18T21:00:05-05:00");
  check(c::parse_hhmm("23:55") == 1435 && c::parse_hhmm("24:00") == -1 && c::parse_hhmm("9:5x") == -1 &&
        c::parse_hhmm("2355") == -1 && c::parse_hhmm("12:60") == -1 && c::parse_hhmm("") == -1,
        "parse_hhmm");
  check(c::how_label(0) == "Mon 00:00" && c::how_label(167) == "Sun 23:00", "how_label");
}

static void env_check(const fs::path &dir) {
  fs::create_directories(dir / "etc");
  {
    std::ofstream f(dir / "etc" / "oca.env");
    f << "# test\nexport OCA_HOME=\"/opt/oca_prod\"\nOCA_CORE='dev'\nOCA_NODE = workstation\nbad key=1\n";
  }
  // the variables the file sets are cleared first (the environment wins over oca.env, so an operator's OCA_HOME or
  // OCA_NODE failed this check: release review 12/09) and put back at the end
  const char *names[] = {"OCA_DATA", "OCA_CORE", "OCA_HOME", "OCA_NODE"};
  std::vector<std::pair<bool, std::string>> saved;
  for(auto n : names) saved.push_back({getenv(n) != nullptr, getenv(n) ? getenv(n) : ""});
  setenv("OCA_DATA", (dir.string() + "/").c_str(), 1);
  unsetenv("OCA_CORE"); unsetenv("OCA_HOME"); unsetenv("OCA_NODE");
  oca::Env e = oca::load_env();
  check(e.data == dir.string() && e.db() == dir.string() + "/db", "oca_env: OCA_DATA and its folders");
  check(e.home == "/opt/oca_prod" && e.core == "dev" && e.get("OCA_NODE") == "workstation" &&
        e.file.count("bad key") == 0, "oca_env: oca.env read (export, quotes, spaces, bad keys skipped)");
  setenv("OCA_CORE", "public", 1);
  check(oca::load_env().core == "public", "oca_env: the environment wins over oca.env");
  for(size_t i = 0; i < saved.size(); i++) {
    if(saved[i].first) setenv(names[i], saved[i].second.c_str(), 1); else unsetenv(names[i]);
  }
}

int main(int argc, char **argv) {
  std::string cases = OCA_CLOCK_CASES;
  std::vector<std::string> args;
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if(a == "--cases" && i + 1 < argc) cases = argv[++i];
    else if(a == "-h" || a == "--help") {
      std::cout << "usage: oca_selftest [--cases FILE] [scratch_dir]\n";
      return 0;
    } else args.push_back(a);
  }
  bool own = args.empty();
  fs::path dir;
  if(own) {
    const char *tmp = getenv("TMPDIR");
    std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/oca_selftest.XXXXXX";
    std::vector<char> t(tmpl.begin(), tmpl.end());
    t.push_back('\0');
    if(!mkdtemp(t.data())) { perror("mkdtemp"); return 1; }
    dir = t.data();
  } else {
    dir = args[0];
    fs::create_directories(dir);
  }
  std::cout << "oca_selftest: DataReel 7.5.2 + oca_common in " << dir.string() << "\n";
  database_check(dir);
  btree_check(dir);
  vector_check(dir);
  clock_check(cases);
  env_check(dir / "env");
  if(own) fs::remove_all(dir);
  std::cout << (failures ? "FAILED: " + std::to_string(failures) + " check(s)" : std::string("all checks passed"))
            << "\n";
  return failures ? 1 : 0;
}
