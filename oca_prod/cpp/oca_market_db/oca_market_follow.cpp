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
// oca_market_follow: one pass of the production market data download (owner 11/19: PROD does all the downloads and
// database work; DEV reads them back read-only). oca_public's oca_market/follow.py twin; the oca_cip_manager runs it
// every follow_every_min (5) at follow_offset_min (2); oca_run.sh runs it only for the repo in flags/primary_download.
//
//   $OCA_DATA/var/oca_market/products/<ET day>.jsonl              the Coinbase products snapshot (appended)
//   $OCA_DATA/var/oca_market/candles/<GRAN>/<ET day>/<P>.jsonl    the CURRENT day's candles rewritten whole each pass
//                                                                 (ONE_HOUR, FIVE_MINUTE; ONE_DAY: this and the last UTC
//                                                                 bars), and yesterday's ONE_HOUR / FIVE_MINUTE files
//                                                                 written once more when missing or written before the
//                                                                 day ended; no bars in the new day's first bar is fine
//   $OCA_DATA/var/oca_market/books/<ET day>/<P>.jsonl             the book of each CIP top 10 coin (appended)
//   $OCA_DATA/var/oca_market/trades/<ET day>/<P>.jsonl            each CIP top 10 coin's last 100 trades summarized
//                                                                 (trade_prints.h: bot / human signs; appended)
//   $OCA_DATA/var/oca_market/futures/<ET day>.jsonl               the Coinbase futures snapshot (appended)
//
// Universe: BTC-USD, ETH-USD, the CIP top 10, the CIP candidates, the TAM and FAM top 10. Exit 0, 2 = some reads
// failed (listed). Market data only: no keys.
// ----------------------------------------------------------- //
#include <sys/stat.h>

#include <algorithm>
#include <sstream>

#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <string>
#include <vector>

#include "trade_prints.h"
#include "../oca_common/oca_main_guard.h"
#include "bars.h"
#include "futures.h"
#include "oca_env.h"
#include "providers.h"
#include "trader.h"

using namespace oca;
namespace fs = std::filesystem;

static std::vector<std::string> products_of(const std::string &path) {
  std::vector<std::string> out;
  std::ifstream in(path);
  if(!in) return out;
  std::stringstream ss;
  ss << in.rdbuf();
  auto rows = trader::csv_rows(ss.str());
  if(rows.empty()) return out;
  size_t col = std::string::npos;
  for(size_t i = 0; i < rows[0].size(); i++) if(rows[0][i] == "Product") col = i;
  if(col == std::string::npos) return out;
  for(size_t r = 1; r < rows.size(); r++) if(col < rows[r].size() && !rows[r][col].empty()) out.push_back(rows[r][col]);
  return out;
}

static void write_rows(const std::string &path, const std::vector<py::Row> &rows) {
  fs::create_directories(fs::path(path).parent_path());
  std::string tmp = path + ".tmp";
  { std::ofstream f(tmp, std::ios::binary); for(auto &r : rows) f << r.dumps() << "\n"; }
  fs::rename(tmp, path);
}


// ---- the shared download (performance review P1, personal 12/05): a strategy core reuses what the production core's
// pass fetched minutes earlier instead of asking Coinbase again (six cores asked for the same data every 5 minutes and
// shared one per-IP rate limit). Only fresh data is taken: the production file must be younger than
// OCA_SHARED_MARKET_SEC (240) and not being written (older than 3 s); anything else is downloaded as before.
// OCA_SHARED_MARKET=0 turns it off. The production core itself (no OCA_CORE / its own root) never reads another root.
struct Shared {
  std::string root;          // <main data>/var/oca_market, '' = off
  int64_t now = 0, max_age = 240;
  long products = 0, futures = 0, candles = 0, yesterday = 0;
  static int64_t mtime(const std::string &p) { struct stat st; return ::stat(p.c_str(), &st) == 0 ? (int64_t)st.st_mtime : -1; }
  bool fresh(const std::string &p) const {
    int64_t m = mtime(p);
    return !root.empty() && m >= 0 && now - m <= max_age && now - m >= 3;
  }
  // the newest snapshot of an appended snapshot file (every last line with the last line's timestamp_utc), if that
  // stamp is within max_age of now; '' when there is none
  std::string last_snapshot(const std::string &p, long &rows) const {
    rows = 0;
    if(!fresh(p)) return "";
    std::ifstream in(p, std::ios::binary | std::ios::ate);
    if(!in) return "";
    long long size = in.tellg(), take = std::min(size, 8LL * 1024 * 1024);
    in.seekg(size - take);
    std::string buf((size_t)take, '\0');
    in.read(&buf[0], take);
    if(buf.empty() || buf.back() != '\n') return "";              // a snapshot still being written
    auto stamp_of = [](const std::string &l) {
      const std::string key = "\"timestamp_utc\": \"";
      size_t a = l.find(key);
      if(a == std::string::npos) return std::string();
      a += key.size();
      size_t b = l.find('"', a);
      return b == std::string::npos ? std::string() : l.substr(a, b - a);
    };
    std::vector<std::string> lines;
    size_t end = buf.size() - 1;                                      // the final newline
    std::string stamp;
    bool whole = false;
    while(true) {
      size_t nl = end == 0 ? std::string::npos : buf.rfind('\n', end - 1);
      size_t a = nl == std::string::npos ? 0 : nl + 1;
      if(nl == std::string::npos && take < size) break;              // cut off at the window edge: not trusted
      std::string l = buf.substr(a, end - a);
      std::string st = stamp_of(l);
      if(st.empty()) break;
      if(stamp.empty()) stamp = st;
      if(st != stamp) { whole = true; break; }
      lines.push_back(l);
      if(nl == std::string::npos) { whole = true; break; }
      end = nl;
    }
    if(!whole || lines.empty() || stamp.size() < 19) return "";
    if(now - records::parse_utc(stamp.substr(0, 19) + "Z") > max_age) return "";
    std::string out;
    for(auto it = lines.rbegin(); it != lines.rend(); ++it) out += *it + "\n";
    rows = (long)lines.size();
    return out;
  }
  static void append_text(const std::string &path, const std::string &text) {
    fs::create_directories(fs::path(path).parent_path());
    std::ofstream f(path, std::ios::binary | std::ios::app);
    f << text;
  }
  // a whole candle file copied (temp + rename, as write_rows); false when not copied
  static bool copy_file(const std::string &from, const std::string &to) {
    std::ifstream in(from, std::ios::binary);
    if(!in) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    if(!text.empty() && text.back() != '\n') return false;
    fs::create_directories(fs::path(to).parent_path());
    std::string tmp = to + ".tmp";
    { std::ofstream f(tmp, std::ios::binary); f << text; if(!f) return false; }
    fs::rename(tmp, to);
    return true;
  }
};
inline long count_lines(const std::string &p) { std::ifstream in(p); long n = 0; std::string l; while(std::getline(in, l)) n++; return n; }

int main(int argc, char **argv) {
  int64_t now = (int64_t)time(nullptr);
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    if(a == "--now" && i + 1 < argc) now = std::stoll(argv[++i]);
    else { std::cerr << "usage: oca_market_follow [--now UNIX]\n"; return 64; }
  }
  Env env = load_env();
  std::string var = env.get("OCAvar", env.var()), screeners = env.get("OCAscreeners", env.data + "/screeners");
  providers::MarketData md;
  bars::BarStore store(md, var);
  store.now = [now]() { return now; };
  std::string root = store.root;
  int64_t day = clock::oca_day(now), d0, d1, y0, y1;
  clock::day_bounds(day, d0, d1);
  clock::day_bounds(day - 1, y0, y1);
  long n_products = 0, n_candles = 0, n_books = 0, n_futures = 0, n_yesterday = 0, n_prints = 0;
  std::vector<std::string> failed;
  Shared sh;
  sh.now = now;
  {
    const char *core = getenv("OCA_CORE"), *main = getenv("OCA_CORE_MAIN_DATA"), *off = getenv("OCA_SHARED_MARKET");
    const char *age = getenv("OCA_SHARED_MARKET_SEC");
    if(age && *age) sh.max_age = std::max<int64_t>(30, std::atoll(age));
    std::string mroot = main && *main ? std::string(main) + "/var/oca_market" : "";
    std::error_code ec;
    if(core && *core && !mroot.empty() && !(off && std::string(off) == "0") && fs::is_directory(mroot, ec) &&
       !fs::equivalent(mroot, root, ec))
      sh.root = mroot;
  }
  try {
    std::string snap = sh.last_snapshot(sh.root + "/products/" + clock::day_string(day) + ".jsonl", sh.products);
    if(!snap.empty()) {
      Shared::append_text(root + "/products/" + clock::day_string(day) + ".jsonl", snap);
      n_products = sh.products;
    } else {
      auto prods = md.products("USD", {"coinbase"});
      store.save_products(prods);
      n_products = (long)prods.size();
    }
  } catch(const std::exception &e) { failed.push_back(std::string("products: ") + std::string(e.what()).substr(0, 80)); }
  std::vector<std::string> top = products_of(screeners + "/cip/reports/cip_daytrade_top10.csv"), uni;
  std::set<std::string> seen;
  std::vector<std::string> all = {"BTC-USD", "ETH-USD"};
  all.insert(all.end(), top.begin(), top.end());
  for(auto &p : products_of(screeners + "/cip/reports/cip_candidates.csv")) all.push_back(p);
  for(auto &p : products_of(screeners + "/tam/reports/tam_top10.csv")) all.push_back(p);
  for(auto &p : products_of(screeners + "/fam/reports/fam_top10.csv")) all.push_back(p);
  for(auto &p : all) if(seen.insert(p).second) uni.push_back(p);
  for(auto &pid : uni) {
    for(const char *g : {"ONE_HOUR", "FIVE_MINUTE", "ONE_DAY"}) {
      std::string gs = g;
      try {
        if(gs != "ONE_DAY") {
          // yesterday's file once more when it was written before the day ended (the last bars were still open)
          std::string yp = root + "/candles/" + gs + "/" + clock::day_string(day - 1) + "/" + pid + ".jsonl";
          struct stat st;
          if(stat(yp.c_str(), &st) != 0 || st.st_mtime < y1) {   // missing, or written before the day ended
            std::string sp = sh.root + "/candles/" + gs + "/" + clock::day_string(day - 1) + "/" + pid + ".jsonl";
            if(!sh.root.empty() && Shared::mtime(sp) >= y1 && now - Shared::mtime(sp) >= 3 && Shared::copy_file(sp, yp)) {
              n_yesterday++; sh.yesterday++;                  // production's finished copy of yesterday
            } else
            try {
              auto yr = md.candles(pid, gs, y0, y1, {"coinbase", "kraken"});
              std::vector<py::Row> keep;
              for(auto &r : yr) if(clock::oca_day(records::parse_utc(r.s("start"))) == day - 1) keep.push_back(r);
              if(!keep.empty()) { write_rows(yp, keep); n_yesterday++; }
            } catch(const std::exception &e) { failed.push_back(pid + " " + gs + " yesterday: " + std::string(e.what()).substr(0, 80)); }
          }
        }
        std::string out_path = root + "/candles/" + gs + "/" + clock::day_string(day) + "/" + pid + ".jsonl";
        std::string sp = sh.root + "/candles/" + gs + "/" + clock::day_string(day) + "/" + pid + ".jsonl";
        if(sh.fresh(sp) && Shared::copy_file(sp, out_path)) {     // production's pass a few minutes ago
          long n = count_lines(out_path);
          n_candles += n; sh.candles++;
          continue;
        }
        int64_t start = gs == "ONE_DAY" ? d0 - 86400 : d0;
        std::vector<py::Row> rows;
        try { rows = md.candles(pid, gs, start, now, {"coinbase", "kraken"}); }
        catch(const std::exception &) {
          // the first bar of a new day is still open: no bars yet is not a failure (ONE_DAY always has bars)
          int64_t bar = gs == "ONE_HOUR" ? 3600 : 300;
          if(gs == "ONE_DAY" || now - d0 >= bar) throw;
        }
        std::vector<py::Row> keep;
        if(gs == "ONE_DAY") keep = rows;
        else for(auto &r : rows) if(clock::oca_day(records::parse_utc(r.s("start"))) == day) keep.push_back(r);
        write_rows(root + "/candles/" + gs + "/" + clock::day_string(day) + "/" + pid + ".jsonl", keep);
        n_candles += (long)keep.size();
      } catch(const std::exception &e) { failed.push_back(pid + " " + gs + ": " + std::string(e.what()).substr(0, 80)); }
    }
  }
  for(auto &pid : top) {
    try { store.save_book(md.book(pid, 250, {"coinbase"})); n_books++; }
    catch(const std::exception &e) { failed.push_back(pid + " book: " + std::string(e.what()).substr(0, 80)); }
  }
  {                                   // the top 10's last 100 public trades, summarized (trade_prints.h, 11/24)
    providers::Coinbase pc;
    pc.now = [now]() { return now; };
    for(auto &pid : top) {
      try {
        py::Obj s = prints::summary(pid, pc.trades(pid, 100), records::utc_iso(now));
        std::string path = root + "/trades/" + clock::day_string(day) + "/" + pid + ".jsonl";
        fs::create_directories(fs::path(path).parent_path());
        std::ofstream f(path, std::ios::app | std::ios::binary);
        f << s.dumps() << "\n";
        n_prints++;
      } catch(const std::exception &e) { failed.push_back(pid + " trades: " + std::string(e.what()).substr(0, 80)); }
    }
  }
  try {
    std::string path = root + "/futures/" + clock::day_string(day) + ".jsonl";
    std::string snap = sh.last_snapshot(sh.root + "/futures/" + clock::day_string(day) + ".jsonl", sh.futures);
    if(!snap.empty()) {
      Shared::append_text(path, snap);
      n_futures = sh.futures;
    } else {
      providers::Coinbase cb;
      cb.now = [now]() { return now; };
      auto fut = trader::futures_rows(cb);
      fs::create_directories(fs::path(path).parent_path());
      std::ofstream f(path, std::ios::app | std::ios::binary);
      for(auto &r : fut) f << r.dumps() << "\n";
      n_futures = (long)fut.size();
    }
  } catch(const std::exception &e) { failed.push_back(std::string("futures: ") + std::string(e.what()).substr(0, 80)); }
  std::cout << "products " << n_products << ", candles " << n_candles << ", books " << n_books << ", futures " << n_futures
            << ", yesterday " << n_yesterday << ", trades " << n_prints << ", failed " << failed.size() << "\n";
  if(!sh.root.empty())
    std::cout << "shared from production: products " << sh.products << ", futures " << sh.futures << ", candle files "
              << sh.candles << ", yesterday files " << sh.yesterday << "\n";
  for(auto &x : failed) std::cerr << "  " << x << "\n";
  return failed.empty() ? 0 : 2;
}
