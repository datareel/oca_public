// ----------------------------------------------------------- //
// C++ Source Code File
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
// oca_news_fetch: one read of the crypto news providers (news.h) as JSONL NEWS_ITEM rows on stdout, the status rows
// on stderr (or --status FILE as JSON):
//
//   oca_news_fetch [--settings FILE] [--names a,b,...] [--status FILE] [--replay DIR]
//
// --replay DIR answers every request from DIR/index.json ({url: file}) instead of the network (tests). Keys are
// read from the environment or key files and never printed.
// ----------------------------------------------------------- //
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "../oca_common/oca_main_guard.h"
#include "news.h"

using namespace oca;

static std::string slurp(const std::string &p) { std::ifstream in(p, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }

int main(int argc, char **argv) {
  std::string settings_path, names, status_path, replay;
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--settings") settings_path = val();
    else if(a == "--names") names = val();
    else if(a == "--status") status_path = val();
    else if(a == "--replay") replay = val();
    else { std::cerr << "usage: oca_news_fetch [--settings FILE] [--names a,b] [--status FILE] [--replay DIR]\n"; return 2; }
  }
  news::ojson settings = news::ojson::object();
  try {
    if(!settings_path.empty()) settings = news::ojson::parse(slurp(settings_path));
  } catch(const std::exception &e) { std::cerr << "oca_news_fetch: " << settings_path << ": " << e.what() << "\n"; return 2; }
  if(!names.empty()) {
    news::ojson l = news::ojson::array();
    std::stringstream ss(names);
    std::string n;
    while(std::getline(ss, n, ',')) if(!n.empty()) l.push_back(n);
    settings["news_api"] = l;
  }
  news::Get get = nullptr;
  news::ojson index;
  if(!replay.empty()) {
    index = news::ojson::parse(slurp(replay + "/index.json"));
    get = [&](const std::string &url, const http::Headers &) -> std::string {
      if(!index.contains(url)) throw http::HttpError(http::host_of(url), "network", "not recorded", 0);
      return slurp(replay + "/" + index[url].get<std::string>());
    };
  }
  try {
    news::NewsData nd(settings, get);
    std::vector<py::Obj> status;
    std::vector<py::Obj> items = nd.fetch(status);
    for(auto &it : items) std::cout << it.dumps() << "\n";
    py::Obj st = py::Obj::new_list();
    for(auto &s : status) st.push(s);
    if(!status_path.empty()) { std::ofstream f(status_path); f << st.dumps(1) << "\n"; }
    else for(auto &s : status) std::cerr << s.dumps() << "\n";
  } catch(const std::exception &e) {
    std::cerr << "oca_news_fetch: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
