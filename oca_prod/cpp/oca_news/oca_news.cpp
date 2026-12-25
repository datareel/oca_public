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
// oca_news: OCA crypto news (news_store.h, news.h; oca_public's python3 -m oca_news and oca_db feed news twin):
//
//   oca_news fetch     read every news provider, rate, match and store the new headlines (counts per source),
//                      $OCA_DATA/var/oca_news/sources_status.json
//   oca_news hot       the hot list of the last 24 hours
//   oca_news breaking [--minutes 120]   the strong headlines (weight 2+) of the last minutes -> breaking.json, with
//                      "ALERT ..." lines for new bearish weight 3 ones (hack, delisting, insolvency); personal 11/23
//   oca_news learn     the runner / dump cases of the current Coinbase snapshot, and the summary
//   oca_news feed [--day D]   the day's headlines, hot list and cases into the News / News learning DB feeds
//
// Options: --settings FILE (news_api), --products FILE (PRODUCT rows as JSONL instead of the live Coinbase
// snapshot; a missing FILE counts as a failed products call: fetch then reads the newest market_follow snapshot), --replay DIR (recorded answers: DIR/index.json), --now UNIX (tests).
// ----------------------------------------------------------- //
#include <ctime>
#include <filesystem>
#include <functional>
#include <map>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_common/oca_main_guard.h"
#include "bars.h"
#include "news_store.h"
#include "oca_env.h"
#include "providers.h"

using namespace oca;
using py::Obj;

static std::string slurp(const std::string &p) { std::ifstream in(p, std::ios::binary); std::stringstream ss; ss << in.rdbuf(); return ss.str(); }

// s[:n] by code points (UTF-8)
static std::string head_chars(const std::string &s, size_t n) {
  size_t i = 0, k = 0;
  while(i < s.size() && k < n) { unsigned char c = (unsigned char)s[i]; i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; k++; }
  return s.substr(0, std::min(i, s.size()));
}

// ---- cli.py index_products ----
// The products a fetch matches headlines to. A failed products call must not stop the news (sim 12/23: a Coinbase
// 503 or 429 ended every fetch before any feed was read): `live` (Coinbase, then CoinGecko), then the newest
// market_follow snapshot ($OCAvar/oca_market/products/<day>.jsonl, its last row per product, in first-seen order),
// then none (the headlines are stored unmatched; the rating and the breaking rules read the text alone).
// `note` = "" when live.
static std::vector<py::Row> index_products(const std::function<std::vector<py::Row>()> &live, const std::string &var,
                                           std::string &note) {
  std::string err;
  try { note.clear(); return live(); } catch(const std::exception &e) { err = e.what(); }
  std::string d = var + "/oca_market/products";
  std::vector<std::string> days;
  std::error_code ec;
  if(std::filesystem::is_directory(d, ec))
    for(auto &f : std::filesystem::directory_iterator(d, ec)) {
      std::string n = f.path().filename().string();
      if(n.size() > 6 && n.compare(n.size() - 6, 6, ".jsonl") == 0) days.push_back(n);
    }
  std::sort(days.begin(), days.end());
  for(auto it = days.rbegin(); it != days.rend(); ++it) {
    std::vector<py::Row> rows;
    std::map<std::string, size_t> at;
    std::ifstream in(d + "/" + *it);
    std::string line;
    while(std::getline(in, line)) {
      py::Row r;
      try { r = bars::parse_row(line); } catch(...) { continue; }
      std::string pid = r.s("product_id");
      if(pid.empty()) continue;
      auto f = at.find(pid);
      if(f == at.end()) { at[pid] = rows.size(); rows.push_back(r); } else rows[f->second] = r;
    }
    if(!rows.empty()) {
      note = "products: " + err + "; using the snapshot of " + it->substr(0, it->size() - 6) + " (" + std::to_string(rows.size()) + " products)";
      return rows;
    }
  }
  note = "products: " + err + "; no snapshot either, the headlines are stored unmatched";
  return {};
}

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: oca_news fetch|hot|breaking|learn|feed [options]\n"; return 2; }
  std::string cmd = argv[1], settings_path, products_path, replay, day;
  long long minutes = 120;
  int64_t now = (int64_t)time(nullptr);
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--settings") settings_path = val();
    else if(a == "--products") products_path = val();
    else if(a == "--replay") replay = val();
    else if(a == "--now") now = std::stoll(val());
    else if(a == "--day") day = val();
    else if(a == "--minutes") minutes = std::stoll(val());
    else { std::cerr << "oca_news: unknown argument " << a << "\n"; return 2; }
  }
  Env env = load_env();
  std::string var = env.get("OCAvar", env.var());
  newsdb::Store st(var);
  auto products = [&]() -> std::vector<py::Row> {
    if(!products_path.empty()) {
      if(!std::filesystem::exists(products_path)) throw std::runtime_error("products file " + products_path + " not found");
      return bars::read_lines(products_path);
    }
    providers::MarketData md;
    return md.products("USD", {"coinbase"});
  };
  // fetch: Coinbase, then CoinGecko (the products backup), then the snapshot (index_products)
  auto fetch_products = [&]() -> std::vector<py::Row> {
    if(!products_path.empty()) return products();
    providers::MarketData md;
    return md.products("USD", {"coinbase", "coingecko"});
  };
  try {
    if(cmd == "fetch") {
      news::ojson settings = settings_path.empty() ? news::ojson::object() : news::ojson::parse(slurp(settings_path));
      news::Get get = nullptr;
      news::ojson index;
      if(!replay.empty()) {
        index = news::ojson::parse(slurp(replay + "/index.json"));
        get = [&](const std::string &url, const http::Headers &) -> std::string {
          if(!index.contains(url)) throw http::HttpError(http::host_of(url), "network", "not recorded", 0);
          return slurp(replay + "/" + index[url].get<std::string>());
        };
      }
      std::string note;
      newsdb::Index idx = newsdb::index(index_products(fetch_products, var, note));
      if(!note.empty()) std::cout << note << "\n";
      std::vector<Obj> status;
      std::vector<Obj> items = news::NewsData(settings, get).fetch(status);
      std::vector<Obj> fresh = newsdb::add(st, items, idx, now);
      std::map<std::string, int> by;
      for(auto &r : fresh) by[r.get("source")->text()]++;
      for(auto &s : status) {
        char b[256];
        snprintf(b, sizeof(b), "%-16s %-10s %3lld read, %3d new ", s.get("name")->text().c_str(), s.get("kind")->text().c_str(),
                 s.get("items")->i, by[s.get("name")->text()]);
        std::cout << b << (s.get("ok")->truthy() ? "" : "ERROR " + s.get("error")->text()) << "\n";
      }
      std::filesystem::create_directories(st.root);
      Obj doc = Obj::new_dict();
      Obj sl = Obj::new_list();
      for(auto &s : status) sl.push(s);
      doc.set("time", Obj::str(clock::stamp(now))); doc.set("sources", sl);
      { std::ofstream f(st.root + "/sources_status.json"); f << doc.dumps(1); }
      std::cout << "new headlines: " << fresh.size() << "\n";
      return 0;
    }
    if(cmd == "hot") {
      auto h = newsdb::hot(st, now);
      for(size_t i = 0; i < h.size() && i < 25; i++) {
        char b[512];
        snprintf(b, sizeof(b), "%-12s %2lld items, %lld bearish, %lld bullish, net %+lld  ", h[i].first.c_str(), h[i].second.items,
                 h[i].second.bearish, h[i].second.bullish, h[i].second.net);
        std::cout << b << head_chars(h[i].second.last_title, 70) << "\n";
      }
      return 0;
    }
    if(cmd == "breaking") {      // $OCAvar/oca_news/breaking.json; "ALERT ..." lines for the new bearish weight 3 ones
      Obj last;
      try { last = py::loads(slurp(st.root + "/breaking.json")); } catch(...) { last = Obj::none(); }
      std::vector<std::string> alerted;
      const Obj *al = last.kind == Obj::DICT ? last.get("alerted") : nullptr;
      if(al && al->kind == Obj::LIST) for(auto &x : al->list) alerted.push_back(x.text());
      std::vector<Obj> fresh;
      Obj items = newsdb::breaking(st, now, minutes, alerted, fresh);
      for(auto &f : fresh) alerted.push_back(f.get("id")->text());
      if(alerted.size() > 200) alerted.erase(alerted.begin(), alerted.end() - 200);
      Obj al2 = Obj::new_list();
      for(auto &x : alerted) al2.push(Obj::str(x));
      Obj doc = Obj::new_dict();
      doc.set("generated", Obj::str(clock::stamp(now))); doc.set("window_min", Obj::integer(minutes)); doc.set("items", items);
      doc.set("alerted", al2);
      std::filesystem::create_directories(st.root);
      { std::ofstream f(st.root + "/.breaking.json.tmp"); f << doc.dumps(1); }
      std::filesystem::rename(st.root + "/.breaking.json.tmp", st.root + "/breaking.json");
      std::cout << items.list.size() << " breaking headlines in the last " << minutes << " min\n";
      for(auto &f : fresh) {
        std::string coins;
        const Obj *fp = f.get("products");
        if(fp && fp->kind == Obj::LIST) for(auto &p : fp->list) coins += (coins.empty() ? "" : ",") + p.text();
        std::cout << "ALERT " << (coins.empty() ? "market" : coins) << ": " << f.get("title")->text() << " (" << f.get("source")->text() << ")\n";
      }
      return 0;
    }
    if(cmd == "learn") {
      std::string path, note;
      // the snapshot when the products call fails (sim 12/23: the news job ended rc 1 in an outage)
      std::vector<py::Row> rows = index_products(fetch_products, var, note);
      if(!note.empty()) std::cout << note << "\n";
      if(rows.empty()) { std::cout << "learn: skipped, no products\n"; return 0; }
      auto fresh = newsdb::save_cases(st, newsdb::cases(st, rows, now), now, path);
      std::cout << fresh.size() << " new cases -> " << path << "\n";
      std::cout << newsdb::summary(st).dumps(1) << "\n";
      return 0;
    }
    if(cmd == "feed") {
      std::string today = clock::day_string(clock::oca_day(now));
      if(day.empty()) day = today;
      std::vector<Obj> items = st.read_day(day);
      std::vector<std::pair<std::string, newsdb::Hot>> h;
      if(day == today) h = newsdb::hot(st, now);
      std::string p1, p2;
      size_t n1 = ocadb::feeds::append(var, "news", day, newsdb::news_objects(day, items, day == today ? &h : nullptr, now), p1);
      std::vector<Obj> cs = newsdb::read_lines(st.root + "/learn/" + day + ".jsonl");
      size_t n2 = ocadb::feeds::append(var, "news_learn", day, newsdb::learn_objects(day, cs, now), p2);
      std::cout << p1 << ": " << n1 << " new objects\n" << p2 << ": " << n2 << " new objects\n";
      return 0;
    }
    std::cerr << "oca_news: unknown command " << cmd << "\n";
    return 2;
  } catch(const std::exception &e) {
    std::cerr << "oca_news: " << e.what() << "\n";
    return 1;
  }
}
