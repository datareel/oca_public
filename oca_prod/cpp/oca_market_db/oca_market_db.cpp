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
// oca_market_db: the OCA market object database (FORMAT.md, market_objects.h).
//
//   oca_market_db --day YYYY-MM-DD --import-cache          the day from the bar cache oca_public / oca_fetch write:
//                 $OCA_DATA/var/oca_market/candles/<GRANULARITY>/<day>/<PRODUCT>.jsonl (CANDLE rows) and
//                 books/<day>/<PRODUCT>.jsonl (BOOK rows), plus products/<day>.jsonl (PRODUCT rows) when there
//   oca_market_db --day YYYY-MM-DD --import-jsonl FILE    add a JSONL file of market objects (FORMAT.md) to the day
//   oca_market_db --day YYYY-MM-DD --export               write the day's text export (the master copy)
//   oca_market_db --import FILE                           rebuild a day from its text export (day by day import)
//   oca_market_db --day YYYY-MM-DD --check                the day's checks + an export round trip
//   oca_market_db --day YYYY-MM-DD --show [--product P]   the tree with each object's narrative
//
// Paths (oca_env.h): days in $OCA_DATA/db/market/oodb/YYYY/MM/DD/, exports in $OCA_DATA/db/market/export/YYYY/MM/DD.txt.
// --root DIR replaces $OCA_DATA/db/market (tests). One writer per root (writer.lock). Exit 0 = done, 1 = failed,
// 2 = bad arguments.
// ----------------------------------------------------------- //

#include <sys/file.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "../oca_common/oca_main_guard.h"
#include "market_objects.h"
#include "oca_clock.h"
#include "oca_env.h"
#include "ocadb_export.h"
#include "ocadb_store.h"

namespace fs = std::filesystem;

// ---- the bar cache import ----
static std::vector<std::string> jsonl_lines(const std::string &path) {
  std::vector<std::string> out;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) if(!line.empty()) out.push_back(line);
  return out;
}
static double jnum(const nlohmann::json &j, const char *k) {
  auto it = j.find(k);
  if(it == j.end() || !it->is_number()) return ocadb::nan();
  return it->get<double>();
}
static std::string jstr(const nlohmann::json &j, const char *k) {
  auto it = j.find(k);
  return it != j.end() && it->is_string() ? it->get<std::string>() : "";
}
static int64_t jflag(const nlohmann::json &j, const char *k) {
  auto it = j.find(k);
  if(it == j.end() || it->is_null()) return -1;
  if(it->is_boolean()) return it->get<bool>() ? 1 : 0;
  if(it->is_number()) return it->get<double>() != 0 ? 1 : 0;
  return -1;
}
static int64_t jtime_us(const nlohmann::json &j, const char *k) {
  int64_t t = 0;
  return ocadb::parse_utc_iso(jstr(j, k), t) ? t * 1000000 : 0;
}

// The finest granularity first (the day bar is built from it)
static const char *GRANS[] = {"ONE_MINUTE", "FIVE_MINUTE", "FIFTEEN_MINUTE", "THIRTY_MINUTE", "ONE_HOUR", "TWO_HOUR",
                              "SIX_HOUR", "ONE_DAY"};

static int import_cache(ocadb::DayStore &st, const std::string &cache, const std::string &day) {
  using namespace ocamarket;
  size_t added = 0, kept = 0, bad = 0;
  int64_t d0 = 0, d1 = 0;
  oca::clock::day_bounds(oca::clock::days_from_civil(std::stoi(day.substr(0, 4)), (unsigned)std::stoi(day.substr(5, 2)),
                                                     (unsigned)std::stoi(day.substr(8, 2))), d0, d1);
  // the root
  int64_t root = st.find(day_id(day));
  if(!root) {
    MarketDay md;
    md.event_id = day_id(day); md.time_us = d0 * 1000000; md.day = day; md.source = "bar cache";
    int64_t days = oca::clock::oca_day(d0);
    md.weekend = oca::clock::weekday_of_days(days) >= 5 ? 1 : 0;
    root = st.append(md, 0);
    st.set_root(root);
    added++;
  }
  std::map<std::string, int64_t> coins;     // product -> CoinDay address
  std::map<std::string, CoinDay> coin_obj;
  auto coin = [&](const std::string &p) -> int64_t {
    auto it = coins.find(p);
    if(it != coins.end()) return it->second;
    int64_t at = st.find(coin_id(day, p));
    if(!at) {
      CoinDay c;
      c.event_id = coin_id(day, p); c.time_us = d0 * 1000000; c.product_id = p;
      size_t dash = p.find('-');
      c.symbol = p.substr(0, dash); c.quote = dash == std::string::npos ? "" : p.substr(dash + 1);
      at = st.append(c, root);
      added++;
    }
    coins[p] = at;
    return at;
  };
  // products/<day>.jsonl: the PRODUCT rows (the last row of a product wins)
  std::string prod_file = cache + "/products/" + day + ".jsonl";
  std::map<std::string, nlohmann::json> products;
  if(fs::exists(prod_file))
    for(auto &l : jsonl_lines(prod_file)) {
      try { auto j = ocadb::py_json_parse(l); if(!jstr(j, "product_id").empty()) products[jstr(j, "product_id")] = j; }
      catch(...) { bad++; }
    }
  // candles
  std::map<std::string, bool> day_bar_done;
  for(const char *g : GRANS) {
    std::string dir = cache + "/candles/" + g + "/" + day;
    if(!fs::is_directory(dir)) continue;
    std::vector<fs::path> files;
    for(auto &e : fs::directory_iterator(dir)) if(e.path().extension() == ".jsonl") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for(auto &f : files) {
      std::string p = f.stem().string();
      std::string id = candles_id(day, p, g);
      if(st.find(id)) { kept++; continue; }
      CandleSet cs;
      cs.event_id = id; cs.product_id = p; cs.granularity = g; cs.time_us = d0 * 1000000;
      for(auto &l : jsonl_lines(f.string())) {
        nlohmann::json j;
        try { j = ocadb::py_json_parse(l); } catch(...) { bad++; continue; }
        int64_t t = 0;
        if(!ocadb::parse_utc_iso(jstr(j, "start"), t)) { bad++; continue; }
        cs.start.push_back((double)t); cs.open.push_back(jnum(j, "open")); cs.high.push_back(jnum(j, "high"));
        cs.low.push_back(jnum(j, "low")); cs.close.push_back(jnum(j, "close")); cs.volume.push_back(jnum(j, "volume"));
        if(cs.source.empty()) cs.source = jstr(j, "source");
      }
      int64_t parent = coin(p);
      if(!st.append(cs, parent)) { std::cerr << "oca_market_db: " << id << " would not write\n"; return 1; }
      added++;
      if(!day_bar_done[p] && !cs.start.empty()) {     // the day bar from the finest candles
        CoinDay &c = coin_obj[p];
        c.day_open = cs.open.front(); c.day_close = cs.close.back();
        double hi = -INFINITY, lo = INFINITY, v = 0, qv = 0;
        for(size_t i = 0; i < cs.start.size(); i++) {
          if(!std::isnan(cs.high[i])) hi = std::max(hi, cs.high[i]);
          if(!std::isnan(cs.low[i])) lo = std::min(lo, cs.low[i]);
          if(!std::isnan(cs.volume[i])) { v += cs.volume[i]; qv += cs.volume[i] * cs.close[i]; }
        }
        c.day_high = std::isinf(hi) ? ocadb::nan() : hi; c.day_low = std::isinf(lo) ? ocadb::nan() : lo;
        c.day_volume = v; c.day_quote_volume = qv;
        c.source = cs.source;
        day_bar_done[p] = true;
      }
    }
  }
  // books
  std::string bdir = cache + "/books/" + day;
  if(fs::is_directory(bdir)) {
    std::vector<fs::path> files;
    for(auto &e : fs::directory_iterator(bdir)) if(e.path().extension() == ".jsonl") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    for(auto &f : files) {
      std::string p = f.stem().string();
      for(auto &l : jsonl_lines(f.string())) {
        nlohmann::json j;
        try { j = ocadb::py_json_parse(l); } catch(...) { bad++; continue; }
        int64_t t = jtime_us(j, "time");
        if(!t) { bad++; continue; }
        oca::clock::Local et = oca::clock::to_et(t / 1000000);
        char hms[16];
        snprintf(hms, sizeof(hms), "%02d%02d%02d", et.hour, et.minute, et.second);
        std::string id = book_id(day, p, hms);
        if(st.find(id)) { kept++; continue; }
        BookSnapshot b;
        b.event_id = id; b.time_us = t; b.product_id = p;
        b.best_bid = jnum(j, "best_bid"); b.best_ask = jnum(j, "best_ask"); b.mid = jnum(j, "mid");
        b.spread_pct = jnum(j, "spread_pct");
        b.bid_depth_05 = jnum(j, "bid_depth_0.5pct_usd"); b.ask_depth_05 = jnum(j, "ask_depth_0.5pct_usd");
        b.bid_depth_2 = jnum(j, "bid_depth_2pct_usd"); b.ask_depth_2 = jnum(j, "ask_depth_2pct_usd");
        b.source = jstr(j, "source");
        if(!st.append(b, coin(p))) { std::cerr << "oca_market_db: " << id << " would not write\n"; return 1; }
        added++;
      }
    }
  }
  for(auto &pr : products) coin(pr.first);
  // the coins' product facts and day bars, rewritten in place
  for(auto &c : coins) {
    auto o = st.read(c.second);
    if(!o) continue;
    auto *cd = (CoinDay *)o.get();
    auto it = coin_obj.find(c.first);
    if(it != coin_obj.end() && !std::isnan(it->second.day_open)) {
      cd->day_open = it->second.day_open; cd->day_high = it->second.day_high; cd->day_low = it->second.day_low;
      cd->day_close = it->second.day_close; cd->day_volume = it->second.day_volume;
      cd->day_quote_volume = it->second.day_quote_volume;
      if(cd->source.empty()) cd->source = it->second.source;
    }
    auto pj = products.find(c.first);
    if(pj != products.end()) {
      const nlohmann::json &j = pj->second;
      cd->symbol = jstr(j, "symbol"); cd->name = jstr(j, "name"); cd->quote = jstr(j, "quote");
      cd->price = jnum(j, "price"); cd->change_24h_pct = jnum(j, "change_24h_pct"); cd->volume_24h = jnum(j, "volume_24h");
      cd->quote_volume_24h = jnum(j, "quote_volume_24h"); cd->volume_change_24h_pct = jnum(j, "volume_change_24h_pct");
      cd->status = jstr(j, "status");
      cd->trading_disabled = jflag(j, "trading_disabled"); cd->cancel_only = jflag(j, "cancel_only");
      cd->limit_only = jflag(j, "limit_only"); cd->post_only = jflag(j, "post_only"); cd->is_new = jflag(j, "new");
      cd->base_increment = jnum(j, "base_increment"); cd->quote_increment = jnum(j, "quote_increment");
      cd->base_min_size = jnum(j, "base_min_size"); cd->source = jstr(j, "source");
      int64_t t = jtime_us(j, "timestamp_utc");
      if(t) cd->time_us = t;
    }
    st.rewrite(*cd, true);
  }
  {
    auto o = st.read(root);
    auto *md = (MarketDay *)o.get();
    md->products = (int64_t)st.find_class(CLS_COIN_DAY).size();
    st.rewrite(*md, true);
  }
  st.commit_batch();
  std::cout << "bar cache " << day << ": " << added << " objects added, " << kept << " already in the day, " << bad
            << " unreadable rows\n";
  return bad ? 1 : 0;
}

static int usage() {
  std::cerr << "usage: oca_market_db [--root DIR] --day YYYY-MM-DD (--import-cache | --import-jsonl FILE | --export | --check | --show "
               "[--product P])\n       oca_market_db [--root DIR] --import EXPORT_FILE\n";
  return 2;
}

static bool valid_day(const std::string &d) {
  return d.size() == 10 && d[4] == '-' && d[7] == '-' && isdigit((unsigned char)d[0]) && isdigit((unsigned char)d[9]);
}

// One writer per root: an flock on <root>/writer.lock, held for the program's life
static bool lock_writer(const std::string &root) {
  std::error_code ec;
  fs::create_directories(root, ec);
  std::string p = root + "/writer.lock";
  int fd = open(p.c_str(), O_RDWR | O_CREAT, 0644);
  if(fd < 0 || flock(fd, LOCK_EX | LOCK_NB) != 0) {
    std::cerr << "oca_market_db: another writer holds " << p << "\n";
    return false;
  }
  return true;   // the descriptor stays open until exit
}

int main(int argc, char **argv) {
  std::string root, day, jsonl, import_file, product;
  bool do_cache = false, do_export = false, do_check = false, do_show = false;
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--root") root = val();
    else if(a == "--day") day = val();
    else if(a == "--import-jsonl") jsonl = val();
    else if(a == "--import") import_file = val();
    else if(a == "--product") product = val();
    else if(a == "--export") do_export = true;
    else if(a == "--import-cache") do_cache = true;
    else if(a == "--check") do_check = true;
    else if(a == "--show") do_show = true;
    else if(a == "-h" || a == "--help") { usage(); return 0; }
    else { std::cerr << "oca_market_db: unknown argument " << a << "\n"; return usage(); }
  }
  oca::Env env = oca::load_env();
  if(root.empty()) root = env.db() + "/market";
  std::string oodb = root + "/oodb", exports = root + "/export";
  const ocadb::ClassTable &t = ocamarket::classes();

  if(!import_file.empty()) {
    std::ifstream in(import_file, std::ios::binary);
    if(!in) { std::cerr << "oca_market_db: cannot read " << import_file << "\n"; return 1; }
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    size_t at = text.find(" day=");
    std::string d = at == std::string::npos ? "" : text.substr(at + 5, 10);
    if(!valid_day(d)) { std::cerr << "oca_market_db: no day in the export header\n"; return 1; }
    if(!lock_writer(root)) return 1;
    std::string dir = ocadb::day_dir(oodb, d);
    if(fs::exists(dir + "/objects.gxd")) {
      std::cerr << "oca_market_db: " << dir << " exists: an import only builds a missing day\n";
      return 1;
    }
    ocadb::DayStore st(t);
    st.database = "market";
    st.node = (uint8_t)ocadb::node_id(env.node);
    if(!st.open(dir, d, true)) return 1;
    std::string why = ocadb::import_text(st, text);
    if(!why.empty()) {
      st.rollback();
      st.close();
      std::error_code ec;
      fs::remove_all(dir, ec);
      std::cerr << "oca_market_db: import of " << import_file << " failed: " << why << " (the day was removed)\n";
      return 1;
    }
    std::cout << "imported " << st.objects() << " objects into " << dir << "\n";
    return 0;
  }

  if(!valid_day(day)) return usage();
  std::string dir = ocadb::day_dir(oodb, day);

  if(do_cache) {
    if(!lock_writer(root)) return 1;
    ocadb::DayStore st(t);
    st.database = "market";
    st.node = (uint8_t)ocadb::node_id(env.node);
    if(!st.open(dir, day, true)) return 1;
    std::string cache = env.get("OCAvar", env.var()) + "/oca_market";
    return import_cache(st, cache, day);
  }

  if(!jsonl.empty()) {
    if(!lock_writer(root)) return 1;
    std::ifstream in(jsonl);
    if(!in) { std::cerr << "oca_market_db: cannot read " << jsonl << "\n"; return 1; }
    ocadb::DayStore st(t);
    st.database = "market";
    st.node = (uint8_t)ocadb::node_id(env.node);
    if(!st.open(dir, day, true)) return 1;
    ocadb::JsonlResult r = ocadb::import_jsonl(st, in, fs::path(jsonl).filename().string());
    // keep MarketDay.products = the CoinDays under the root
    if(st.root()) {
      auto o = st.read(st.root());
      if(o && o->cls == ocamarket::CLS_MARKET_DAY) {
        auto *md = (ocamarket::MarketDay *)o.get();
        int64_t n = (int64_t)st.find_class(ocamarket::CLS_COIN_DAY).size();
        if(md->products != n) { md->products = n; st.rewrite(*md, true); st.commit_batch(); }
      }
    }
    std::cout << jsonl << ": " << r.lines << " lines, " << r.objects << " objects added, " << r.skipped
              << " already in the day, " << r.errors.size() << " errors\n";
    for(auto &e : r.errors) std::cout << "  " << e << "\n";
    return r.errors.empty() ? 0 : 1;
  }

  ocadb::DayStore st(t);
  st.database = "market";
  if(!st.open(dir, day, false)) { std::cerr << "oca_market_db: no market day " << day << " in " << oodb << "\n"; return 1; }

  if(do_export) {
    std::string why, path = ocadb::export_day(st, exports, &why);
    if(path.empty()) { std::cerr << "oca_market_db: export failed: " << why << "\n"; return 1; }
    std::cout << "exported " << day << " to " << path << "\n";
    return 0;
  }
  if(do_check) {
    std::string why = st.check();
    std::cout << (why.empty() ? "ok   " : "FAIL ") << day << " checks" << (why.empty() ? "" : ": " + why) << "\n";
    std::string scratch = (fs::temp_directory_path() / ("oca_market_db_rt." + std::to_string(getpid()))).string();
    std::string rt = ocadb::round_trip(st, scratch);
    std::cout << (rt.empty() ? "ok   " : "FAIL ") << day << " export round trip" << (rt.empty() ? "" : ": " + rt) << "\n";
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
