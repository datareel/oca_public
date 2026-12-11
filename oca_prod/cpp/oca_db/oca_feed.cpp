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
// oca_feed: the database feeds from production's files (feeds.h; oca_public's python -m oca_db feed twin).
//
//   oca_feed cip [--stamp YYYYMMDD_HHMMSS] [--reports DIR] [--core NAME]     a CIP run -> var/oca_db/cip/<day>.jsonl
//   oca_feed learn --day YYYY-MM-DD [--mode virtual] [--api coinbase] [--core NAME]
//   oca_feed journal [--day D] [--mode virtual] [--core NAME]   refusals, missed winners, the scorecard, the loss reviews -> journal/<day>.jsonl
//   oca_feed settings [--day D]          a snapshot of each settings file that changed, its changed keys -> settings/
//   oca_feed realtime [--day D] [--core NAME]   market events, trader events, manager runs -> realtime/<day>.jsonl
//                                                                           a trader ledger -> var/oca_db/learn/<day>.jsonl
// Then oca_db --database cip|learn --day DAY --import-feed builds the database day.
// ----------------------------------------------------------- //

#include <iostream>
#include <string>
#include <vector>

#include <fstream>
#include <sstream>

#include "feeds.h"
#include "feeds_more.h"
#include "oca_env.h"

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: oca_feed cip|learn|journal|settings|realtime [options]\n"; return 2; }
  std::string kind = argv[1], stamp, reports, core = "public", day, mode = "virtual", api = "coinbase";
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--stamp") stamp = val();
    else if(a == "--reports") reports = val();
    else if(a == "--core") core = val();
    else if(a == "--day") day = val();
    else if(a == "--mode") mode = val();
    else if(a == "--api") api = val();
    else { std::cerr << "oca_feed: unknown argument " << a << "\n"; return 2; }
  }
  oca::Env env = oca::load_env();
  std::string var = env.get("OCAvar", env.var());
  try {
    std::vector<oca::py::Obj> objs;
    std::string d, path;
    ocadb::feeds::ScanState scan_state;            // realtime: the products scan state, saved after the append
    std::string rt_feed, rt_state;
    if(kind == "cip") {
      if(reports.empty()) reports = env.get("OCAscreeners", env.data + "/screeners") + "/cip/reports";
      if(stamp.empty()) {     // the current list's run: cip_market.json Generated (YYYY-MM-DD HH:MM:SS ET)
        std::ifstream in(reports + "/cip_market.json");
        std::stringstream ss;
        ss << in.rdbuf();
        oca::py::Obj m = ss.str().empty() ? oca::py::Obj::none() : oca::py::loads(ss.str());
        const oca::py::Obj *g = m.kind == oca::py::Obj::DICT ? m.get("Generated") : nullptr;
        std::string gs = g ? g->text() : "";
        if(gs.size() < 19) { std::cerr << "oca_feed cip: no --stamp and no Generated in " << reports << "/cip_market.json\n"; return 2; }
        stamp = gs.substr(0, 4) + gs.substr(5, 2) + gs.substr(8, 2) + "_" + gs.substr(11, 2) + gs.substr(14, 2) + gs.substr(17, 2);
      }
      d = ocadb::feeds::run_objects(reports, stamp, core, objs);
    } else if(kind == "learn") {
      if(day.empty()) { std::cerr << "oca_feed learn: --day is needed\n"; return 2; }
      std::string ledger = env.get("OCAtrading", env.data + "/trading") + "/" + api + "/" + mode + "/" + day + ".jsonl";
      if(!std::filesystem::exists(ledger)) { std::cout << ledger << ": no ledger\n"; return 0; }
      d = mode == "virtual_futures" ? ocadb::feeds::futures_day_objects(ledger, api, core, objs) : ocadb::feeds::day_objects(ledger, api, mode, core, objs);
    } else if(kind == "journal" || kind == "settings" || kind == "realtime") {
      using namespace ocadb::feeds;
      int64_t now = (int64_t)time(nullptr);
      if(const char *t = getenv("OCA_FEED_NOW")) now = std::stoll(t);     // tests
      d = day.empty() ? oca::clock::day_string(oca::clock::oca_day(now)) : day;
      std::string trading = env.get("OCAtrading", env.data + "/trading");
      if(kind == "journal") {
        std::string led = trading + "/" + api + "/" + mode + "/" + d + ".jsonl";
        std::vector<oca::py::Obj> ledger = std::filesystem::exists(led) ? read_records(led) : std::vector<oca::py::Obj>();
        std::string val = env.get("OCAscreeners", env.data + "/screeners") + "/cip/validation/cip_validation_" + d + ".csv";
        std::vector<oca::py::Obj> outcomes = std::filesystem::exists(val) ? oca::trader::read_csv_records(val) : std::vector<oca::py::Obj>();
        objs = journal_objects(d, std::filesystem::exists(led) ? led : "", ledger, outcomes, mode, core, now);
        auto lo = loss_objects(d, read_losses(trading + "/" + api + "/" + mode + "/losses/" + d + ".jsonl"), mode, core, now);
        objs.insert(objs.end(), lo.begin(), lo.end());
      } else if(kind == "settings") {
        std::vector<std::pair<std::string, std::string>> saved;
        objs = settings_objects(d, env.data, trading, env.get("OCAetc", env.etc()), var, now, saved);
        path = var + "/oca_db/settings/" + d + ".jsonl";
        size_t n = objs.empty() ? 0 : append(var, "settings", d, objs, path);
        for(auto &sv : saved) { std::ofstream f(sv.first, std::ios::binary); f << sv.second; }
        std::cout << path << ": " << n << " new objects\n";
        return 0;
      } else {
        // the day's market events, streamed from the products file (not the whole file in memory; review 12/04)
        std::string pp = var + "/oca_market/products/" + d + ".jsonl";
        // the day's market events: only the lines added since the last run (the scan state), else the whole file
        rt_feed = var + "/oca_db/realtime/" + d + ".jsonl";
        rt_state = var + "/oca_db/realtime/." + d + ".products_scan.json";
        std::vector<oca::py::Obj> market = std::filesystem::exists(pp) ? market_events_since(pp, rt_feed, rt_state, scan_state) : std::vector<oca::py::Obj>();
        std::vector<LedgerSet> ledgers;
        for(const char *m : {"virtual", "virtual_futures", "paper", "live"}) {
          std::string lp = trading + "/coinbase/" + m + "/" + d + ".jsonl";
          if(std::filesystem::exists(lp)) ledgers.push_back({"coinbase", m, core, read_records(lp)});
        }
        std::vector<History> managers;
        if(std::filesystem::is_directory(var))
          for(auto &e : std::filesystem::recursive_directory_iterator(var)) {
            if(e.path().filename() != "history.jsonl") continue;
            std::string dir = e.path().parent_path().string();
            if(e.path().parent_path().parent_path().filename() == "oca_db" || dir.find("oca_") == std::string::npos || dir.find("manager") == std::string::npos) continue;
            managers.push_back({std::filesystem::relative(dir, var).string(), read_records(e.path().string())});
          }
        std::sort(managers.begin(), managers.end(), [](const History &a, const History &b) { return a.name < b.name; });
        objs = realtime_objects_of(d, market, ledgers, managers, now);
      }
    } else { std::cerr << "oca_feed: unknown feed " << kind << "\n"; return 2; }
    size_t n = ocadb::feeds::append(var, kind, d, objs, path);
    if(kind == "realtime" && scan_state.doc.kind == oca::py::Obj::DICT) ocadb::feeds::save_scan_state(rt_state, scan_state, path);
    std::cout << path << ": " << n << " new objects\n";
  } catch(const std::exception &e) {
    std::cerr << "oca_feed: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
