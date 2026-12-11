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
// oca_db: the OCA object databases built from the shared spec (spec_classes.h): cip (the CIP runs, their scan rows,
// picks, block levels and outcomes), learn (the trader record: trade days, books, trades, fills, lessons), news,
// news_learn, patterns and forecast. One database day per OCA day, the same layer and formats as the market database.
//
//   oca_db --database DB --day YYYY-MM-DD --import-feed     the day's feed file $OCA_DATA/var/oca_db/<DB>/<day>.jsonl
//   oca_db --database DB --day YYYY-MM-DD --import-jsonl F  another JSONL file of the database's objects
//   oca_db --database DB --day YYYY-MM-DD --export          the day's text export (the master copy)
//   oca_db --database DB --import EXPORT_FILE               a day rebuilt from its export
//   oca_db --database DB --day YYYY-MM-DD --check | --show [--product P]
//   oca_db --classes [--database DB]                        the class list (id, name, parent, members)
//
// Days in $OCA_DATA/db/<DB>/oodb/YYYY/MM/DD/, exports in $OCA_DATA/db/<DB>/export/YYYY/MM/DD.txt; --root replaces
// $OCA_DATA/db/<DB> (tests). One writer per database (writer.lock). Exit 0 done, 1 failed, 2 bad arguments.
// ----------------------------------------------------------- //

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>
#include <string>

#include "../oca_common/oca_main_guard.h"
#include "oca_env.h"
#include "ocadb_export.h"
#include "ocadb_store.h"
#include "spec_classes.h"

namespace fs = std::filesystem;

static int usage() {
  std::cerr << "usage: oca_db --database cip|learn|news|news_learn|patterns|forecast|realtime|journal|settings [--root DIR] --day YYYY-MM-DD (--import-feed | "
               "--import-jsonl FILE | --export | --check | --show [--product P])\n       oca_db --database DB --import EXPORT\n"
               "       oca_db --classes [--database DB]\n";
  return 2;
}

static bool lock_writer(const std::string &root) {
  std::error_code ec;
  fs::create_directories(root, ec);
  std::string p = root + "/writer.lock";
  int fd = open(p.c_str(), O_RDWR | O_CREAT, 0644);
  if(fd < 0 || flock(fd, LOCK_EX | LOCK_NB) != 0) { std::cerr << "oca_db: another writer holds " << p << "\n"; return false; }
  return true;
}

int main(int argc, char **argv) {
  std::string db, root, day, jsonl, import_file, product;
  bool feed = false, do_export = false, do_check = false, do_show = false, classes = false;
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--database") db = val();
    else if(a == "--root") root = val();
    else if(a == "--day") day = val();
    else if(a == "--import-feed") feed = true;
    else if(a == "--import-jsonl") jsonl = val();
    else if(a == "--import") import_file = val();
    else if(a == "--product") product = val();
    else if(a == "--export") do_export = true;
    else if(a == "--check") do_check = true;
    else if(a == "--show") do_show = true;
    else if(a == "--classes") classes = true;
    else if(a == "-h" || a == "--help") { usage(); return 0; }
    else { std::cerr << "oca_db: unknown argument " << a << "\n"; return usage(); }
  }
  if(classes) {
    for(auto &s : ocadb::spec_classes()) {
      if(!db.empty() && db != s.database) continue;
      std::cout << s.id << " " << s.name << " (" << s.database << (*s.parent ? std::string(", under ") + s.parent : std::string("")) << "):";
      for(auto &f : s.fields) std::cout << " " << f.name << ":" << f.type;
      std::cout << "\n";
    }
    return 0;
  }
  static const std::set<std::string> dbs = {"cip", "learn", "news", "news_learn", "patterns", "forecast", "realtime", "journal", "settings"};
  if(!dbs.count(db)) return usage();
  ocadb::ClassTable t = ocadb::generic_table(ocadb::spec_classes(), db);
  oca::Env env = oca::load_env();
  if(root.empty()) root = env.get("OCAdb", env.db()) + "/" + db;
  std::string oodb = root + "/oodb", exports = root + "/export";
  auto valid_day = [](const std::string &d) { return d.size() == 10 && d[4] == '-' && d[7] == '-'; };

  if(!import_file.empty()) {
    std::ifstream in(import_file, std::ios::binary);
    if(!in) { std::cerr << "oca_db: cannot read " << import_file << "\n"; return 1; }
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    size_t at = text.find(" day=");
    std::string d = at == std::string::npos ? "" : text.substr(at + 5, 10);
    if(!valid_day(d)) { std::cerr << "oca_db: no day in the export header\n"; return 1; }
    if(!lock_writer(root)) return 1;
    std::string dir = ocadb::day_dir(oodb, d);
    if(fs::exists(dir + "/objects.gxd")) { std::cerr << "oca_db: " << dir << " exists: an import only builds a missing day\n"; return 1; }
    ocadb::DayStore st(t);
    st.database = db;
    st.node = (uint8_t)ocadb::node_id(env.node);
    if(!st.open(dir, d, true)) return 1;
    std::string why = ocadb::import_text(st, text);
    if(!why.empty()) {
      st.rollback(); st.close();
      std::error_code ec;
      fs::remove_all(dir, ec);
      std::cerr << "oca_db: import failed: " << why << " (the day was removed)\n";
      return 1;
    }
    std::cout << "imported " << st.objects() << " objects into " << dir << "\n";
    return 0;
  }
  if(!valid_day(day)) return usage();
  std::string dir = ocadb::day_dir(oodb, day);
  if(feed) jsonl = env.get("OCAvar", env.var()) + "/oca_db/" + db + "/" + day + ".jsonl";
  if(!jsonl.empty()) {
    if(!fs::exists(jsonl)) { std::cout << jsonl << ": no feed file (nothing to import)\n"; return 0; }
    if(!lock_writer(root)) return 1;
    std::ifstream in(jsonl);
    ocadb::DayStore st(t);
    st.database = db;
    st.node = (uint8_t)ocadb::node_id(env.node);
    if(!st.open(dir, day, true)) return 1;
    ocadb::JsonlResult r = ocadb::import_jsonl(st, in, fs::path(jsonl).filename().string());
    std::cout << jsonl << ": " << r.lines << " lines, " << r.objects << " objects added, " << r.skipped << " already in the day, "
              << r.errors.size() << " errors\n";
    for(auto &e : r.errors) std::cout << "  " << e << "\n";
    return r.errors.empty() ? 0 : 1;
  }
  ocadb::DayStore st(t);
  st.database = db;
  if(!st.open(dir, day, false)) { std::cerr << "oca_db: no " << db << " day " << day << " in " << oodb << "\n"; return 1; }
  if(do_export) {
    std::string why, path = ocadb::export_day(st, exports, &why);
    if(path.empty()) { std::cerr << "oca_db: export failed: " << why << "\n"; return 1; }
    std::cout << "exported " << db << " " << day << " to " << path << "\n";
    return 0;
  }
  if(do_check) {
    std::string why = st.check();
    std::cout << (why.empty() ? "ok   " : "FAIL ") << db << " " << day << " checks" << (why.empty() ? "" : ": " + why) << "\n";
    std::string scratch = (fs::temp_directory_path() / ("oca_db_rt." + std::to_string(getpid()))).string();
    std::string rt = ocadb::round_trip(st, scratch);
    std::cout << (rt.empty() ? "ok   " : "FAIL ") << db << " " << day << " export round trip" << (rt.empty() ? "" : ": " + rt) << "\n";
    return why.empty() && rt.empty() ? 0 : 1;
  }
  if(do_show) {
    st.consistent([&]() {
      st.walk([&](ocadb::Object &o, int depth) {
        if(!product.empty() && depth > 0) {
          std::vector<std::string> k;
          o.keys(k);
          if(k.empty() || k[0] != product) return;
        }
        std::cout << std::string(depth * 2, ' ') << o.class_name() << " " << o.event_id << "\n"
                  << std::string(depth * 2 + 2, ' ') << o.narrative << "\n";
      });
    });
    return 0;
  }
  return usage();
}
