// ----------------------------------------------------------- //
// C++ Header File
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
// bars.h: the bar store (oca_public python/oca_market/bars.py's twin, the same files byte for byte): candles
// cached by OCA day, so 30 days of hourly bars fetch only the missing days. Temporary (var/, not backed up); the
// durable copy is the market database (oca_market_db --import-cache).
//
//   $OCA_DATA/var/oca_market/candles/<GRANULARITY>/<YYYY-MM-DD>/<PRODUCT>.jsonl   CANDLE rows of that OCA day
//   $OCA_DATA/var/oca_market/books/<YYYY-MM-DD>/<PRODUCT>.jsonl                   BOOK rows, appended
//   $OCA_DATA/var/oca_market/products/<YYYY-MM-DD>.jsonl                          PRODUCT rows, appended per snapshot
//
// A day file is written whole (atomic rename) and only once the OCA day is over; the current day is always
// fetched fresh. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_BARS_H__
#define __OCA_BARS_H__

#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "providers.h"
#include "records.h"

namespace oca {
namespace bars {

namespace fs = std::filesystem;
using py::Row;
using providers::json;

inline std::string day_str(int64_t days) { return clock::day_string(days); }

// One JSONL line -> a Row in the file's key order (Python json.loads keeps it); NaN read back as NaN
inline Row parse_row(const std::string &line) {
  // Python's NaN / Infinity tokens are not JSON: mark them, parse, then put them back
  std::string clean;
  bool inq = false;
  for(size_t i = 0; i < line.size(); i++) {
    char c = line[i];
    if(inq) { clean += c; if(c == '\\' && i + 1 < line.size()) clean += line[++i]; else if(c == '"') inq = false; continue; }
    if(c == '"') { inq = true; clean += c; continue; }
    if(line.compare(i, 3, "NaN") == 0) { clean += "\"\\u0000NaN\""; i += 2; continue; }
    if(line.compare(i, 9, "-Infinity") == 0) { clean += "\"\\u0000-Inf\""; i += 8; continue; }
    if(line.compare(i, 8, "Infinity") == 0) { clean += "\"\\u0000Inf\""; i += 7; continue; }
    clean += c;
  }
  json j = json::parse(clean);
  Row r;
  for(auto it = j.begin(); it != j.end(); ++it) {
    const json &v = it.value();
    if(v.is_string()) {
      std::string s = v.get<std::string>();
      if(s == std::string("\0NaN", 4)) { r[it.key()] = py::Value::number(records::nan()); continue; }
      if(s == std::string("\0Inf", 4)) { r[it.key()] = py::Value::number(INFINITY); continue; }
      if(s == std::string("\0-Inf", 5)) { r[it.key()] = py::Value::number(-INFINITY); continue; }
    }
    r[it.key()] = providers::jval(&v);
  }
  return r;
}

inline std::vector<Row> read_lines(const std::string &path) {
  std::vector<Row> out;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) {
    bool blank = true;
    for(char c : line) if(!isspace((unsigned char)c)) blank = false;
    if(!blank) out.push_back(parse_row(line));
  }
  return out;
}

inline void write_lines(const std::string &path, const std::vector<Row> &rows) {
  fs::create_directories(fs::path(path).parent_path());
  std::string tmp = (fs::path(path).parent_path() / ("." + fs::path(path).filename().string() + "." +
                                                      std::to_string(getpid()) + ".tmp")).string();
  {
    std::ofstream f(tmp, std::ios::binary);
    for(auto &r : rows) f << r.dumps() << "\n";
  }
  fs::rename(tmp, path);
}

inline void append_lines(const std::string &path, const std::vector<Row> &rows) {
  fs::create_directories(fs::path(path).parent_path());
  std::ofstream f(path, std::ios::binary | std::ios::app);
  for(auto &r : rows) f << r.dumps() << "\n";
}

class BarStore {
public:
  providers::MarketData &market;
  std::string root;                      // $OCA_DATA/var/oca_market
  std::function<int64_t()> now = providers::now_s;

  BarStore(providers::MarketData &m, const std::string &var_dir) : market(m), root(var_dir + "/oca_market") {}

  std::string day_file(const std::string &pid, const std::string &g, int64_t days) const {
    return root + "/candles/" + providers::upper(g) + "/" + day_str(days) + "/" + pid + ".jsonl";
  }

  // CANDLE rows with start in [start, end), oldest first: cached whole days + fetched missing days
  std::vector<Row> candles(const std::string &pid, const std::string &g, int64_t start, int64_t end) {
    int64_t today = clock::oca_day(now());
    std::vector<Row> out;
    int64_t day = clock::oca_day(start), last = clock::oca_day(end - 1);
    for(; day <= last; day++) {
      int64_t d0, d1;
      clock::day_bounds(day, d0, d1);
      std::string path = day_file(pid, g, day);
      std::vector<Row> rows;
      if(day < today && fs::exists(path)) rows = read_lines(path);
      else {
        rows = market.candles(pid, g, d0, std::min(d1, now()));
        if(day < today && !rows.empty()) write_lines(path, rows);
      }
      int64_t lo = std::max(start, d0), hi = std::min(end, d1);
      for(auto &r : rows) {
        int64_t t = records::parse_utc(r.s("start"));
        if(lo <= t && t < hi) out.push_back(r);
      }
    }
    return out;
  }

  std::string save_book(const Row &book) {
    std::string t = book.s("time");
    int64_t when = t.empty() ? now() : records::parse_utc(t.substr(0, 19) + "Z");
    std::string path = root + "/books/" + day_str(clock::oca_day(when)) + "/" + book.s("product_id") + ".jsonl";
    append_lines(path, {py::ordered(book, records::BOOK())});
    return path;
  }

  std::string save_products(const std::vector<Row> &rows) {
    if(rows.empty()) return "";
    std::string stamp = rows[0].s("timestamp_utc");
    int64_t when = stamp.empty() ? now() : records::parse_utc(stamp);
    std::string path = root + "/products/" + day_str(clock::oca_day(when)) + ".jsonl";
    std::vector<Row> o;
    for(auto &r : rows) o.push_back(py::ordered(r, records::PRODUCT()));
    append_lines(path, o);
    return path;
  }
};

}  // namespace bars
}  // namespace oca

#endif  // __OCA_BARS_H__
