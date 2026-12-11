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
// oca_cores: the model core registry from the command line (oca_public's python3 -m oca_cores.registry, the same
// commands and output):
//
//   oca_cores list                      every core and its role
//   oca_cores show [NAME]               the core's manifest (defaults filled in, checked)
//   oca_cores env [NAME]                export lines that point a shell at the core's root (none for production)
//   oca_cores init NAME [--owner U] [--node H] [--base CORE]
//   oca_cores promote NAME [--force] [--now T]  make NAME production (23:55-01:00 ET, no open positions)
//   oca_cores check-mode MODE [NAME]    exit 0 when the core may run MODE (paper / live: the production core only)
//   oca_cores site [--data MAIN] [--out FILE] [--now EPOCH]   the ocacore.com site export (site_export.h)
//
// Reads and writes only $OCA_DATA/cores/ (OCA_CORE_MAIN_DATA wins, so a core's own shell finds the main root).
// ----------------------------------------------------------- //
#include <iostream>
#include <string>
#include <vector>

#include "../oca_common/oca_main_guard.h"
#include "registry.h"
#include "scoreboard.h"
#include "agent.h"
#include "site_export.h"

using namespace oca::cores;

static int usage() {
  std::cerr << "usage: oca_cores list | show [NAME] | env [NAME] | init NAME [--owner U] [--node H] [--base CORE] | "
               "promote NAME [--force] | check-mode MODE [NAME] | scoreboard [--data MAIN] [--books] | site [--data MAIN] [--out FILE] [--now EPOCH] | agent --core NAME [--point pick_review|trade_plan|nightly_tune] [--due] [--event] [--at T]\n";
  return 2;
}

int main(int argc, char **argv) {
  if(argc < 2) return usage();
  std::string cmd = argv[1];
  std::vector<std::string> pos;
  std::string owner, node, base = PUBLIC, data, core_opt, at, point, model, out;
  bool force = false, due = false, with_books = false, event = false;
  int64_t now = (int64_t)time(nullptr);
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--owner") owner = val();
    else if(a == "--node") node = val();
    else if(a == "--base") base = val();
    else if(a == "--force") force = true;
    else if(a == "--now") now = std::stoll(val());
    else if(a == "--data") data = val();
    else if(a == "--out") out = val();           // site: the file to write (default $OCA_DATA/ocacore/oca_cores.json)
    else if(a == "--core") core_opt = val();     // agent: the AI agent core
    else if(a == "--at") at = val();             // agent (tests): the US Eastern time YYYY-MM-DDTHH:MM:SS
    else if(a == "--point") { point = val(); if(point != "pick_review" && point != "trade_plan" && point != "nightly_tune" && point != "hold_plan") return usage(); }   // agent: the decision point
    else if(a == "--model") model = val();       // agent hold_plan: tam or fam
    else if(a == "--due") due = true;            // agent trade_plan: only when every_min has passed since the last run
    else if(a == "--event") event = true;        // agent trade_plan: an OSA event bus wake (12/08; the new events go in the context)
    else if(a == "--books") with_books = true;   // scoreboard: also every book marked (books.json + a second line)
    else if(a.rfind("--", 0) == 0) return usage();
    else pos.push_back(a);
  }
  std::string name = pos.empty() ? "" : pos[0];
  std::string main_dir = main_data_dir();
  try {
    if(cmd == "list") {
      json reg = load_registry(main_dir);
      for(auto &n : core_names(reg)) {
        char b[256];
        snprintf(b, sizeof(b), "%-20s %s", n.c_str(), n == production(reg) ? "production" : "dev");
        std::cout << b << "\n";
      }
    } else if(cmd == "show") {
      std::cout << resolve(name).manifest.dump(2, ' ', true) << "\n";
    } else if(cmd == "env") {
      for(auto &kv : env_for(name)) std::cout << "export " << kv.first << "=" << kv.second << "\n";
    } else if(cmd == "init") {
      if(name.empty()) return usage();
      std::cout << init(main_dir, name, owner, node, base) << "\n";
    } else if(cmd == "promote") {
      if(name.empty()) return usage();
      set_production(main_dir, name, now, force);
      std::cout << "production core: " << name << "\n";
    } else if(cmd == "scoreboard") {     // scoreboard.h: var/oca_scoreboard/scoreboard.json + one summary line
      std::string root = data.empty() ? main_dir : abspath(data);
      oca::py::Obj b = scoreboard::build(root, "", false);
      scoreboard::write(root, b);
      scoreboard::apply_kills(root, b);
      std::cout << scoreboard::summary(b) << "\n";
      if(with_books) {     // 11/30: every book marked (shorts, TAM, FAM too), var/oca_scoreboard/books.json; off for the parity test
        oca::py::Obj bk = scoreboard::books(root);
        scoreboard::write_books(root, bk);
        std::cout << scoreboard::books_summary(bk) << "\n";
      }
    } else if(cmd == "site") {           // site_export.h: the ocacore.com site export, ocacore/oca_cores.json (ocacore-site/1)
      std::string root = data.empty() ? main_dir : abspath(data);
      oca::py::Obj doc = site::build(root, now);
      std::string p = site::write(root, doc, out);
      std::cout << site::summary(doc) << " -> " << std::filesystem::path(p).filename().string() << "\n";
    } else if(cmd == "agent") {          // agent.h: one decision point of the AI agent core (pick_review or trade_plan)
      auto r = agent::run(core_opt.empty() ? name : core_opt, at, at, point, due, model, event);
      std::cout << r.dump(-1, ' ', false, nlohmann::ordered_json::error_handler_t::replace) << "\n";
      std::string s = r["status"].get<std::string>();
      return s == "applied" || s == "off" || s == "skipped" ? 0 : 1;
    } else if(cmd == "agent-rows") {     // tests (agent_parity.py): plan_rows over the core's day trade list, as JSON
      Core c = resolve(core_opt.empty() ? name : core_opt);
      auto rows = scoreboard::csv_rows(agent::slurp(c.root + "/screeners/cip/reports/cip_daytrade_top10.csv"));
      std::vector<oca::py::Obj> base;
      for(size_t r = 1; r < rows.size(); r++) {
        oca::py::Obj o = oca::py::Obj::new_dict();
        for(size_t i = 0; i < rows[0].size(); i++) o.set(rows[0][i], oca::py::Obj::str(i < rows[r].size() ? rows[r][i] : ""));
        base.push_back(o);
      }
      oca::py::Obj out = oca::py::Obj::new_list();
      for(auto &r : agent::plan_rows(c.root, at.substr(0, 10), agent::agent_config(c.manifest), base)) out.push(r);
      std::cout << out.dumps() << "\n";
    } else if(cmd == "check-mode") {
      if(name.empty()) return usage();
      std::string mode = name, core = pos.size() > 1 ? pos[1] : "";
      Core c = resolve(core);
      bool ok = mode == "off" || mode == "virtual" || ((mode == "paper" || mode == "live") && c.production());
      std::cout << c.name << " (" << (c.production() ? "production" : "dev") << "): " << mode << (ok ? " allowed" : " refused") << "\n";
      return ok ? 0 : 1;
    } else return usage();
  } catch(const CoreError &e) {
    std::cerr << "error: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
