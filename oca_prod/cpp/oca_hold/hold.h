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
// hold.h: the plan engine TAM and FAM share (oca_public python/oca_hold data.py, run.py and profiles.py twins):
// daily bars from a disk cache (Coinbase ONE_DAY candles are UTC days), hourly bars since a time, the volume pool,
// one run end to end (candidates, analysis, the top 10, the plan book followed hour by hour, new plans), the watch
// lists of the profiles, and the data files: <key>_top10.csv, <key>_candidates.csv, <key>_plans.json,
// <key>_summary.json, the archive copies and the pages (hold_pages.h). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_HOLD_HOLD_H__
#define __OCA_HOLD_HOLD_H__

#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "bars.h"
#include "frame.h"
#include "htmlkit.h"
#include "indicators.h"
#include "plans.h"
#include "providers.h"
#include "pyobj.h"
#include "trader.h"
#include "universe.h"

namespace oca {
namespace hold {

using cip::Frame;

// What a run reads from the market (live: the providers and the bar cache; replay: recorded answers)
struct HoldSource {
  virtual ~HoldSource() {}
  virtual std::vector<py::Row> products() = 0;
  virtual std::vector<py::Row> candles(const std::string &product, const std::string &granularity, long long hours) = 0;   // throws
  virtual bool fear_greed(Obj &out) = 0;
  virtual std::vector<py::Row> coin_info(int top) = 0;    // CoinGecko markets (FAM)
};

struct DataError : std::runtime_error { explicit DataError(const std::string &m) : std::runtime_error(m) {} };

struct Daily {           // closed daily bars indexed by the UTC bar start, the source, the latest price
  Frame bars;
  std::string source;
  double price = NAN;
};

inline const std::vector<std::string> &CACHE_COLUMNS() {
  static const std::vector<std::string> v = {"start", "open", "high", "low", "close", "volume", "source"};
  return v;
}
const int REFRESH_DAYS = 4, CACHE_DAYS = 2200;

// next_close(now, days_ahead): the daily close (00:00 UTC) at or after now, plus days, as an instant
inline int64_t next_close(int64_t now, long long days) {
  int64_t norm = now - ((now % 86400) + 86400) % 86400;
  int64_t first = now != norm ? norm + 86400 : now;
  return first + days * 86400;
}
inline int64_t close_time(int64_t bar_start) { return bar_start + 86400; }

class HoldData {
public:
  HoldSource &src;
  std::string cache_dir;
  int64_t now;
  std::map<std::pair<std::string, int>, Daily> memo;
  HoldData(HoldSource &s, const std::string &cache, int64_t n) : src(s), cache_dir(cache), now(n) {}

  std::vector<py::Row> fetch(const std::string &product, double days) {
    try { return src.candles(product, "ONE_DAY", (long long)(days * 24) + 24); }
    catch(const std::exception &e) { throw DataError(e.what()); }
  }

  Daily daily(const std::string &product, int days) {
    auto key = std::make_pair(product, days);
    auto it = memo.find(key);
    if(it != memo.end()) return it->second;
    std::string path = cache_dir.empty() ? "" : cache_dir + "/" + product + ".csv";
    struct C { int64_t start; py::Row r; };
    std::vector<C> cached;
    if(!path.empty() && fs::is_regular_file(path)) {
      for(auto &o : trader::read_csv_records(path)) {
        py::Row r;
        for(auto &kv : o.dict) {
          if(kv.second.kind == Obj::FLOAT) r[kv.first] = py::Value::number(kv.second.f);
          else if(kv.second.kind == Obj::INT) r[kv.first] = py::Value::number((double)kv.second.i);
          else r[kv.first] = py::Value::str(kv.second.pystr());
        }
        cached.push_back({records::parse_utc(r.s("start")), r});
      }
    }
    bool fresh = false, covers = false;
    if(!cached.empty()) {
      int64_t first = cached[0].start, last = cached[0].start;
      for(auto &c : cached) { first = std::min(first, c.start); last = std::max(last, c.start); }
      fresh = (now - last) <= 30 * 86400;
      covers = first <= now - (int64_t)days * 86400 || (long long)cached.size() >= CACHE_DAYS - 5;
    }
    std::vector<py::Row> fresh_rows;
    if(fresh && covers) {
      int64_t last = cached[0].start;
      for(auto &c : cached) last = std::max(last, c.start);
      fresh_rows = fetch(product, (double)(now - last) / 86400.0 + REFRESH_DAYS);
    } else fresh_rows = fetch(product, days);
    std::string source = fresh_rows.empty() ? "" : fresh_rows[0].s("source");
    // concat, drop duplicate starts keeping the last, sort, tail
    std::vector<C> merged = cached;
    for(auto &r : fresh_rows) {
      py::Row x;
      for(auto &k : CACHE_COLUMNS()) { const py::Value *v = r.get(k); x[k] = v ? *v : py::Value::null(); }
      merged.push_back({records::parse_utc(r.s("start")), x});
    }
    std::map<int64_t, py::Row> by;
    for(auto &c : merged) by[c.start] = c.r;
    std::vector<std::pair<int64_t, py::Row>> rows(by.begin(), by.end());
    if((long long)rows.size() > CACHE_DAYS) rows.erase(rows.begin(), rows.end() - CACHE_DAYS);
    if(!path.empty() && !fresh_rows.empty()) {
      std::vector<py::Row> out;
      for(auto &p : rows) { py::Row r = p.second; r["start"] = py::Value::str(records::utc_iso(p.first)); out.push_back(py::ordered(r, CACHE_COLUMNS())); }
      atomic_write(path, cip::to_csv(out, CACHE_COLUMNS()));
    }
    Daily d;
    for(auto &p : rows) {
      if(p.first < now - (int64_t)days * 86400) continue;
      d.bars.time.push_back(p.first);
      d.bars.open.push_back(p.second.f("open")); d.bars.high.push_back(p.second.f("high")); d.bars.low.push_back(p.second.f("low"));
      d.bars.close.push_back(p.second.f("close")); d.bars.volume.push_back(p.second.f("volume"));
    }
    if(!d.bars.size()) throw DataError("no daily bars");
    bool forming = d.bars.time.back() + 86400 > now;
    d.price = d.bars.close.back();
    if(forming) {
      d.bars.time.pop_back(); d.bars.open.pop_back(); d.bars.high.pop_back(); d.bars.low.pop_back(); d.bars.close.pop_back(); d.bars.volume.pop_back();
    }
    d.source = source.empty() ? "cache" : source;
    memo[key] = d;
    return d;
  }

  // hourly bars (bar start instants) from the hour of `since` up to now
  HourBars hourly_since(const std::string &product, int64_t since) {
    since = floor_hour(since);
    long long hours = std::min<long long>(30 * 24, std::max<long long>(1, (long long)((now - since) / 3600) + 2));
    std::vector<py::Row> rows;
    try { rows = src.candles(product, "ONE_HOUR", hours); }
    catch(const std::exception &e) { throw DataError(e.what()); }
    std::map<int64_t, const py::Row *> by;
    for(auto &r : rows) by[records::parse_utc(r.s("start"))] = &r;
    HourBars b;
    for(auto &kv : by) {
      if(kv.first < since || kv.first > now) continue;
      b.time.push_back(kv.first); b.open.push_back(kv.second->f("open")); b.high.push_back(kv.second->f("high"));
      b.low.push_back(kv.second->f("low")); b.close.push_back(kv.second->f("close"));
    }
    return b;
  }
};

// weekly_bars: closed UTC days rolled into Monday-Sunday weeks, labelled by the start of the Sunday bar
inline WeekBars weekly_bars(const Frame &d, std::vector<double> *open = nullptr) {
  WeekBars w;
  if(!d.size()) return w;
  std::map<int64_t, std::vector<size_t>> g;
  for(size_t i = 0; i < d.size(); i++) {
    int64_t day = clock::floor_div(d.time[i], 86400);
    int wd = clock::weekday_of_days(day);
    g[(day + (6 - wd)) * 86400].push_back(i);
  }
  for(auto &kv : g) {
    double o = NAN, c = NAN;
    for(size_t i : kv.second) { if(o != o && d.open[i] == d.open[i]) o = d.open[i]; if(d.close[i] == d.close[i]) c = d.close[i]; }
    if(o != o) continue;
    if(kv.first > d.time.back()) continue;
    w.label.push_back(kv.first); w.close.push_back(c);
    if(open) open->push_back(o);
  }
  return w;
}

// volume_pool: Coinbase USD coins by 24 h dollar volume, no stablecoins or wrapped tokens
inline std::vector<py::Row> volume_pool(const std::vector<py::Row> &snapshot, int top, double min_quote_volume) {
  std::vector<py::Row> df;
  for(auto &r : snapshot) {
    std::string q = r.get("quote") ? r.get("quote")->dump() : "";
    std::string quote = r.get("quote") && r.get("quote")->kind == py::Value::STR ? r.s("quote") : (r.get("quote") && r.get("quote")->kind == py::Value::NUL ? "None" : q);
    for(auto &c : quote) c = (char)toupper((unsigned char)c);
    if(quote != "USD") continue;
    std::string base = r.get("symbol") && r.get("symbol")->kind == py::Value::STR ? r.s("symbol") : "NONE";
    for(auto &c : base) c = (char)toupper((unsigned char)c);
    if(trader::STABLECOINS().count(base) || trader::WRAPPED().count(base)) continue;
    const py::Value *st = r.get("status");
    std::string s = st && st->kind == py::Value::STR ? st->s : (st && st->kind == py::Value::NUL ? "nan" : "");
    for(auto &c : s) c = (char)tolower((unsigned char)c);
    if(st && !(s == "online" || s == "nan" || s.empty())) continue;
    py::Row x = r;
    x["quote_volume_24h"] = py::Value::number(cip::to_numeric(r.get("quote_volume_24h")));
    df.push_back(x);
  }
  cip::sort_desc(df, "quote_volume_24h");
  std::vector<py::Row> out;
  long long rank = 1;
  for(auto &r : df) {
    py::Row x = r;
    x["Volume_Rank"] = py::Value::integer(rank);
    if(rank <= top && x.f("quote_volume_24h") >= min_quote_volume) out.push_back(x);
    rank++;
  }
  return out;
}

// ---- the model interface (TAM, FAM) ----
struct Ctx {
  Obj fear_greed;                 // {date, value, label} or None
  bool have_btc = false;
  double btc_close = NAN, btc_sma50 = NAN, btc_sma200 = NAN, btc_ret30 = NAN, btc_ret90 = NAN, btc_price = NAN;
  Obj btc_ret1y, btc_mayer;       // FAM
  std::map<std::string, py::Row> info;   // FAM: CoinGecko by symbol
  bool info_error = false;
  bool have_listed = false;
  std::set<std::string> listed;
};

struct Row {                      // an analyzed coin: the CSV dict and what the warnings need
  Obj r;                          // Product, Name, Score, Rating ... (the candidates CSV columns, in order)
  Obj last;                       // the model's _last
  Frame daily;
};

struct Model {
  std::string key, product;
  int history_days = 400, min_bars = 200, top = 10, keep_runs = 60;
  std::vector<std::string> plan_ratings;
  bool weekly_stop = false;
  int max_new_per_week = 0;       // issue: no more than this many new plans in any 7 days (FAM 12/08: 12 bought on 11/20); 0 = off
  virtual ~Model() {}
  virtual void context(HoldData &d, const std::vector<py::Row> &snapshot, Ctx &ctx) = 0;
  virtual std::vector<std::pair<std::string, py::Row>> universe(HoldData &d, const std::vector<py::Row> &snapshot, Ctx &ctx) = 0;
  virtual Row analyze(const std::string &product, const Daily &daily, const py::Row &snap, Ctx &ctx, int64_t now) = 0;
  virtual bool levels(const Row &row, int64_t now, Obj &out) = 0;    // false: no levels
  virtual std::vector<Warning> warnings(const Row &row, const Obj *plan, Ctx &ctx, int64_t now) = 0;
  // page text (hold_pages.h)
  std::string product_long, title, noun, card_label, description, score_help, watchlist_text;
  std::vector<pages::Col> table_columns;
  virtual std::vector<std::string> facts(const Obj &) const { return {}; }
  virtual std::string market_html(const Ctx &) const { return ""; }
  virtual std::string intro_html() const { return ""; }
  virtual std::string notes_html() const { return ""; }
};

// new_plan(model, product, now, price, row, levels)
inline Obj new_plan(const std::string &model, const std::string &product, int64_t now, double price, const Obj &row, const Obj &lv) {
  clock::Local l = clock::to_et(now);
  char idb[32];
  snprintf(idb, sizeof(idb), "%04d%02u%02u%02d%02d", l.year, l.month, l.day, l.hour, l.minute);
  Obj p = Obj::new_dict();
  p.set("id", Obj::str(model + "-" + product + "-" + idb));
  p.set("model", Obj::str(model)); p.set("product", Obj::str(product));
  const Obj *nm = row.get("Name");
  p.set("name", Obj::str(nm && nm->truthy() ? nm->pystr() : ""));
  p.set("issued", Obj::str(iso(now))); p.set("issued_price", Obj::number(price));
  const Obj *sc = row.get("Score");
  double scv = sc ? sc->num() : NAN;
  p.set("score", std::isfinite(scv) ? Obj::number(scv) : Obj::none());
  const Obj *ra = row.get("Rating"), *re = row.get("Reasons");
  p.set("rating", Obj::str(ra && ra->truthy() ? ra->pystr() : "")); p.set("reasons", Obj::str(re && re->truthy() ? re->pystr() : ""));
  p.set("entry_low", Obj::number(lv.get("entry_low")->num())); p.set("entry_high", Obj::number(lv.get("entry_high")->num()));
  p.set("entry_by", Obj::str(iso(lv.get("entry_by")->i)));
  p.set("entry_weight", Obj::number(lv.get("entry_weight") ? lv.get("entry_weight")->num() : 0.5));
  Obj adds = Obj::new_list();
  if(lv.get("adds"))
    for(auto &a : lv.get("adds")->list) {
      Obj x = Obj::new_dict();
      x.set("label", a.list[0]); x.set("price", Obj::number(a.list[1].num())); x.set("weight", Obj::number(a.list[2].num()));
      x.set("filled", Obj::none());
      adds.push(x);
    }
  p.set("adds", adds);
  p.set("stop", Obj::number(lv.get("stop")->num()));
  p.set("stop_rule", lv.get("stop_rule") ? *lv.get("stop_rule") : Obj::str("low"));
  p.set("stop_text", lv.get("stop_text") ? *lv.get("stop_text") : Obj::str(""));
  Obj tg = Obj::new_list();
  for(auto &t : lv.get("targets")->list) {
    Obj x = Obj::new_dict();
    x.set("label", t.list[0]); x.set("price", Obj::number(t.list[1].num())); x.set("part", Obj::number(t.list[2].num()));
    x.set("eta", Obj::str(iso(t.list[3].i))); x.set("hit", Obj::none());
    tg.push(x);
  }
  p.set("targets", tg);
  p.set("runner", lv.get("runner") ? *lv.get("runner") : Obj::none());
  const Obj *ts = lv.get("time_stop");
  p.set("time_stop", ts && !ts->is_none() ? Obj::str(iso(ts->i)) : Obj::none());
  p.set("time_stop_text", lv.get("time_stop_text") ? *lv.get("time_stop_text") : Obj::str(""));
  p.set("max_hold", Obj::str(iso(lv.get("max_hold")->i)));
  Obj rv = Obj::new_list();
  if(lv.get("reviews")) for(auto &t : lv.get("reviews")->list) rv.push(Obj::str(iso(t.i)));
  p.set("reviews", rv);
  p.set("breakeven_after", lv.get("breakeven_after") ? *lv.get("breakeven_after") : Obj::none());
  p.set("notes", lv.get("notes") ? *lv.get("notes") : Obj::new_list());
  p.set("meta", lv.get("meta") ? *lv.get("meta") : Obj::new_dict());
  p.set("cooldown_days", Obj::number(lv.get("cooldown_days") ? lv.get("cooldown_days")->num() : 3));
  p.set("status", Obj::str("WAITING")); p.set("entered", Obj::none()); p.set("current_stop", Obj::number(lv.get("stop")->num()));
  p.set("held", Obj::number(0.0)); p.set("filled_weight", Obj::number(0.0)); p.set("cost", Obj::number(0.0)); p.set("proceeds", Obj::number(0.0));
  p.set("events", Obj::new_list()); p.set("warnings", Obj::new_dict()); p.set("checked", Obj::str(iso(now)));
  p.set("closed", Obj::none()); p.set("close_reason", Obj::str("")); p.set("close_price", Obj::none()); p.set("result_pct", Obj::none());
  event(p, now, "issued", "Plan issued at " + py::g(price, 6), Obj::number(price));
  if(price <= p["entry_high"].num()) fill(p, "Entry", price, p["entry_weight"].num(), now);
  return p;
}

// delisted: a SELL once a coin has been missing from Coinbase's product list for 6 hours
inline std::vector<Warning> delisted(Obj &plan, Ctx &ctx, int64_t now) {
  if(!plan.has("meta")) plan.set("meta", Obj::new_dict());
  Obj &meta = plan["meta"];
  if(!ctx.have_listed || ctx.listed.empty()) return {};
  if(ctx.listed.count(plan["product"].text())) { meta.pop("missing_since"); return {}; }
  if(!meta.has("missing_since")) meta.set("missing_since", Obj::str(iso(now)));
  std::string since = meta.get("missing_since")->text();
  if(now - when(since) < 6 * 3600) return {};
  Warning w;
  w.code = "delisted"; w.level = "SELL";
  w.text = "No longer trading on Coinbase (missing from its product list since " + fmt_time(since) + ")";
  w.time = now; w.price = Obj::none();
  return {w};
}

struct Result {
  std::string stamp, generated;
  std::vector<std::pair<std::string, Row>> rows;       // in analysis order
  std::vector<std::pair<std::string, std::string>> failed;
  std::set<std::string> too_new;
  std::vector<std::string> picks;
  Row *row(const std::string &p) { for(auto &x : rows) if(x.first == p) return &x.second; return nullptr; }
  bool is_failed(const std::string &p) const { for(auto &x : failed) if(x.first == p) return true; return false; }
  size_t errors() const { size_t n = 0; for(auto &x : failed) if(!too_new.count(x.first)) n++; return n; }
};

inline std::string stamp_of(int64_t t, bool file) {
  clock::Local l = clock::to_et(t);
  char b[40];
  if(file) snprintf(b, sizeof(b), "%04d%02u%02u_%02d%02d%02d", l.year, l.month, l.day, l.hour, l.minute, l.second);
  else snprintf(b, sizeof(b), "%04d-%02u-%02u %02d:%02d:%02d", l.year, l.month, l.day, l.hour, l.minute, l.second);
  return b;
}

// profiles: users and their watch lists
struct WatchList { std::string user, stem, name; std::vector<std::string> products, bad; };

inline bool name_ok(const std::string &n) { static const std::regex re("^[A-Za-z0-9][A-Za-z0-9_.-]{0,63}$"); return std::regex_match(n, re); }

inline bool normalize_product(std::string t, std::string &out) {
  while(!t.empty() && isspace((unsigned char)t.back())) t.pop_back();
  while(!t.empty() && isspace((unsigned char)t.front())) t.erase(0, 1);
  for(auto &c : t) c = (char)toupper((unsigned char)c);
  if(t.find('-') == std::string::npos) t += "-USD";
  static const std::regex re("^[A-Z0-9]{1,20}-[A-Z]{2,6}$");
  if(!std::regex_match(t, re)) return false;
  out = t;
  return true;
}

inline std::vector<WatchList> watchlists(const std::string &root) {
  std::vector<std::string> names;
  const char *dp = getenv("OCAdefault_profile");
  std::string du = dp && *dp && name_ok(dp) ? dp : "opencrypto";
  names.push_back(du);
  std::ifstream pl(root + "/etc/profiles.dat");
  std::string line;
  while(std::getline(pl, line)) {
    std::string w = line.substr(0, line.find('#'));
    while(!w.empty() && isspace((unsigned char)w.back())) w.pop_back();
    while(!w.empty() && isspace((unsigned char)w.front())) w.erase(0, 1);
    if(!w.empty()) names.push_back(w);
  }
  std::vector<std::string> dirs;
  if(fs::is_directory(root + "/profiles")) for(auto &e : fs::directory_iterator(root + "/profiles")) if(e.is_directory()) dirs.push_back(e.path().filename().string());
  std::sort(dirs.begin(), dirs.end());
  names.insert(names.end(), dirs.begin(), dirs.end());
  std::vector<std::string> users;
  for(auto &n : names) if(name_ok(n) && std::find(users.begin(), users.end(), n) == users.end()) users.push_back(n);
  std::vector<WatchList> out;
  for(auto &u : users) {
    std::string folder = root + "/profiles/" + u + "/watchlists";
    if(!fs::is_directory(folder)) continue;
    std::vector<std::string> files;
    for(auto &e : fs::directory_iterator(folder)) if(e.path().extension() == ".txt") files.push_back(e.path().string());
    std::sort(files.begin(), files.end());
    for(auto &f : files) {
      std::string stem = fs::path(f).stem().string();
      if(!name_ok(stem)) continue;
      WatchList wl;
      wl.user = u; wl.stem = stem; wl.name = stem;
      std::replace(wl.name.begin(), wl.name.end(), '_', ' ');
      std::ifstream in(f);
      bool skip = false;
      static const std::regex hdr("#\\s*(NAME|PROC)\\s*:\\s*(.*)$", std::regex::icase);
      while(std::getline(in, line)) {
        std::string t = line;
        while(!t.empty() && isspace((unsigned char)t.back())) t.pop_back();
        while(!t.empty() && isspace((unsigned char)t.front())) t.erase(0, 1);
        if(!t.empty() && t[0] == '#') {
          std::smatch m;
          if(std::regex_match(t, m, hdr)) {
            std::string k = m[1], v = m[2];
            for(auto &c : k) c = (char)toupper((unsigned char)c);
            while(!v.empty() && isspace((unsigned char)v.back())) v.pop_back();
            std::string vu = v;
            for(auto &c : vu) c = (char)toupper((unsigned char)c);
            if(k == "NAME" && !v.empty()) wl.name = v;
            else if(k == "PROC" && vu.rfind("NO", 0) == 0) { skip = true; break; }
          }
          continue;
        }
        std::string body = t.substr(0, t.find('#'));
        std::replace(body.begin(), body.end(), ',', ' ');
        std::istringstream ss(body);
        std::string word;
        while(ss >> word) {
          std::string p;
          if(!normalize_product(word, p)) { wl.bad.push_back(word); continue; }
          if(std::find(wl.products.begin(), wl.products.end(), p) == wl.products.end()) wl.products.push_back(p);
        }
      }
      if(!skip && !wl.products.empty()) out.push_back(wl);
    }
  }
  return out;
}

}  // namespace hold
}  // namespace oca
#include "hold_pages.h"
namespace oca {
namespace hold {

class Runner {
public:
  Model &m;
  std::string root, dir, reports, archive;
  int64_t now;
  HoldData data;
  Result res;
  Ctx ctx;
  std::map<std::string, py::Row> snaps;
  std::map<std::string, std::pair<int64_t, HourBars>> hourly_memo;
  std::function<void(const std::string &)> log = [](const std::string &s) { std::cerr << "oca_hold: " << s << "\n"; };

  Runner(Model &model, const std::string &r, HoldSource &src, int64_t n)
      : m(model), root(r), dir(r + "/screeners/" + model.key), reports(dir + "/reports"), archive(reports + "/archive"), now(n),
        data(src, r + "/proc/crypto_market_data/daily", n) {
    fs::create_directories(archive); fs::create_directories(dir + "/css"); fs::create_directories(data.cache_dir);
    res.stamp = stamp_of(now, true); res.generated = stamp_of(now, false);
  }

  Row *analyze(const std::string &product) {
    if(Row *r = res.row(product)) return r;
    if(res.is_failed(product)) return nullptr;
    try {
      Daily d = data.daily(product, m.history_days);
      if((int)d.bars.size() < m.min_bars) {
        res.failed.push_back({product, "only " + std::to_string(d.bars.size()) + " daily bars, need at least " + std::to_string(m.min_bars)});
        res.too_new.insert(product);
        return nullptr;
      }
      auto it = snaps.find(product);
      py::Row empty;
      Row row = m.analyze(product, d, it == snaps.end() ? empty : it->second, ctx, now);
      row.daily = d.bars;
      res.rows.push_back({product, row});
      return &res.rows.back().second;
    } catch(const DataError &e) {
      res.failed.push_back({product, e.what()});
    } catch(const std::exception &e) {
      res.failed.push_back({product, std::string("Error: ") + e.what()});
    }
    return nullptr;
  }

  const HourBars *hourly(const std::string &product, int64_t since) {
    auto it = hourly_memo.find(product);
    if(it != hourly_memo.end() && it->second.first <= since) return &it->second.second;
    try {
      HourBars b = data.hourly_since(product, since);
      hourly_memo[product] = {since, b};
      return &hourly_memo[product].second;
    } catch(const DataError &e) {
      log(product + ": no hourly bars to follow the plan (" + e.what() + ")");
      return nullptr;
    }
  }

  bool eligible(const Row *r) {
    if(!r) return false;
    std::string ra = r->r.get("Rating")->text();
    return std::find(m.plan_ratings.begin(), m.plan_ratings.end(), ra) != m.plan_ratings.end();
  }

  void follow(Obj &plan) {
    std::string product = plan["product"].text();
    Row *row = analyze(product);
    bool have_price = row != nullptr;
    double price = row ? row->r.get("Price")->num() : NAN;
    const HourBars *bars = hourly(product, when(plan.get("checked")));
    if(!have_price && bars && bars->size()) { price = bars->close.back(); have_price = true; }
    if(!have_price) { log(product + ": no price this run, the plan is left as it is"); return; }
    std::vector<Warning> w = row ? m.warnings(*row, &plan, ctx, now) : std::vector<Warning>();
    auto dl = delisted(plan, ctx, now);
    w.insert(w.end(), dl.begin(), dl.end());
    WeekBars weekly;
    bool use_weekly = row && m.weekly_stop;
    if(use_weekly) weekly = weekly_bars(row->daily);
    update(plan, bars, w, now, price, use_weekly ? &weekly : nullptr);
  }

  bool issue(Obj &book, Row &row) {
    std::string product = row.r.get("Product")->text();
    if(cooling(book, product, now)) return false;
    if(m.max_new_per_week > 0) {
      std::string since = iso(now - 7 * 86400);
      int n = 0;
      for(auto &kv : book["active"].dict) { const Obj *i = kv.second.get("issued"); if(i && i->text() >= since) n++; }
      for(auto &c : book["closed"].list) { const Obj *i = c.get("issued"); if(i && i->text() >= since) n++; }
      if(n >= m.max_new_per_week) { log(product + ": no plan, " + std::to_string(n) + " new plans in the last 7 days (max_new_per_week)"); return false; }
    }
    Obj lv;
    if(!m.levels(row, now, lv)) return false;
    Obj plan = new_plan(m.key, product, now, row.r.get("Price")->num(), row.r, lv);
    apply_warnings(plan, m.warnings(row, &plan, ctx, now), now, row.r.get("Price")->num());
    if(!active(plan["status"].text())) { log(product + ": no plan, " + plan["close_reason"].text()); return false; }
    book["active"].set(product, plan);
    return true;
  }

  void run_book(Obj &book, const std::vector<std::string> &products, bool keep_waiting) {
    std::vector<std::string> keys;
    for(auto &kv : book["active"].dict) keys.push_back(kv.first);
    for(auto &k : keys) {
      Obj &plan = *book["active"].getp(k);
      follow(plan);
      Obj &p2 = *book["active"].getp(k);
      std::string pid = p2["product"].text();
      if(p2["status"].text() == "WAITING" && !keep_waiting && std::find(products.begin(), products.end(), pid) == products.end())
        close(p2, "Cancelled: no longer in the top 10 before the entry", Obj::none(), now, "CANCELLED");
      else if(p2["status"].text() == "WAITING" && !eligible(res.row(pid)))
        close(p2, "Cancelled: the model no longer rates it a buy", Obj::none(), now, "CANCELLED");
    }
    retire(book, now);
    for(auto &p : products) {
      Row *r = res.row(p);
      if(!book["active"].has(p) && eligible(r)) issue(book, *r);
    }
  }

  std::vector<std::pair<std::string, py::Row>> prepare() {
    atomic_write(dir + "/css/" + pages::CSS_FILE, pages::stylesheet_text());
    std::vector<py::Row> snapshot;
    try { snapshot = cip::snapshot_frame(data.src.products()); }
    catch(const std::exception &e) { log(std::string("no snapshot from any source: ") + e.what()); }
    for(auto &r : snapshot) snaps[r.s("product_id")] = r;
    m.context(data, snapshot, ctx);
    std::string source = snapshot.empty() ? "" : snapshot[0].s("source");
    if(source == "coinbase") { ctx.have_listed = true; for(auto &r : snapshot) ctx.listed.insert(r.s("product_id")); }
    auto cands = m.universe(data, snapshot, ctx);
    for(auto &c : cands) {
      py::Row merged = snaps.count(c.first) ? snaps[c.first] : py::Row();
      for(auto &kv : c.second.kv) merged[kv.first] = kv.second;
      snaps[c.first] = merged;
    }
    return cands;
  }

  void run(const std::vector<std::string> &extra, bool with_watchlists) {
    auto cands = prepare();
    std::string book_path = reports + "/" + m.key + "_plans.json";
    Obj book = load_book(book_path);
    std::vector<std::string> symbols, order;
    for(auto &c : cands) order.push_back(c.first);
    for(auto &e : extra) order.push_back(e);
    for(auto &kv : book["active"].dict) order.push_back(kv.first);
    std::set<std::string> seen;
    for(auto &s : order) if(seen.insert(s).second) symbols.push_back(s);
    for(auto &s : symbols) analyze(s);
    std::vector<Row *> ranked;
    for(auto &x : res.rows) if(eligible(&x.second) && !cooling(book, x.first, now)) ranked.push_back(&x.second);
    std::stable_sort(ranked.begin(), ranked.end(), [](Row *a, Row *b) {
      double x = a->r.get("Score")->num(), y = b->r.get("Score")->num();
      if(x != y) return -x < -y;
      return a->r.get("Product")->text() < b->r.get("Product")->text();
    });
    res.picks.clear();
    for(size_t i = 0; i < ranked.size() && (int)i < m.top; i++) res.picks.push_back(ranked[i]->r.get("Product")->text());
    run_book(book, res.picks, false);
    std::vector<std::string> kept;
    for(auto &p : res.picks) if(book["active"].has(p)) kept.push_back(p);
    res.picks = kept;
    for(size_t i = (size_t)m.top; i < ranked.size(); i++) {
      if((int)res.picks.size() >= m.top) break;
      std::string p = ranked[i]->r.get("Product")->text();
      if(!book["active"].has(p)) issue(book, *ranked[i]);
      if(book["active"].has(p)) res.picks.push_back(p);
    }
    save_book(book_path, book);
    write_top(book);
    if(with_watchlists) run_watchlists();
  }

  // levels_frame: one line per coin with its plan's levels, dates and warnings
  std::vector<py::Row> levels_frame(const std::vector<std::pair<Row *, const Obj *>> &items) {
    std::vector<py::Row> out;
    auto V = [](const Obj &o) -> py::Value {
      switch(o.kind) {
        case Obj::NONE: return py::Value::null();
        case Obj::BOOL: return py::Value::boolean(o.b);
        case Obj::INT: return py::Value::integer(o.i);
        case Obj::FLOAT: return py::Value::number(o.f);
        case Obj::STR: return py::Value::str(o.s);
        default: return py::Value::str(o.pystr());
      }
    };
    for(auto &it : items) {
      Row *row = it.first;
      const Obj *plan = it.second;
      if(!row && !plan) continue;
      py::Row rec;
      rec["Product"] = py::Value::str(row ? row->r.get("Product")->text() : plan->get("product")->text());
      const Obj *nm = row ? row->r.get("Name") : nullptr;
      rec["Name"] = nm && nm->truthy() ? V(*nm) : (plan && plan->get("name") ? V(*plan->get("name")) : py::Value::str(""));
      rec["Score"] = row && row->r.get("Score") ? V(*row->r.get("Score")) : py::Value::null();
      rec["Rating"] = row && row->r.get("Rating") ? V(*row->r.get("Rating")) : py::Value::null();
      const Obj *pr = row ? row->r.get("Price") : nullptr;
      rec["Price"] = pr ? V(*pr) : py::Value::null();
      if(plan) {
        double pv = pr ? pr->num() : 0;
        auto act = action(*plan, pr ? &pv : nullptr);
        rec["Status"] = py::Value::str(act.first); rec["Action"] = py::Value::str(act.second);
        for(const char *k : {"issued", "entry_low", "entry_high", "entry_by", "entry_weight", "entered"}) {
          static const std::map<std::string, std::string> nm2 = {{"issued", "Issued"}, {"entry_low", "Entry_Low"}, {"entry_high", "Entry_High"},
                                                                 {"entry_by", "Entry_By"}, {"entry_weight", "Entry_Weight"}, {"entered", "Entered"}};
          rec[nm2.at(k)] = V(*plan->get(k));
        }
        rec["Average_Cost"] = V(average_cost(*plan));
        rec["Held"] = V(*plan->get("held")); rec["Stop"] = V(*plan->get("current_stop")); rec["Stop_Rule"] = V(*plan->get("stop_rule"));
        rec["Time_Stop"] = V(*plan->get("time_stop")); rec["Max_Hold"] = V(*plan->get("max_hold"));
        rec["Result_Pct"] = active(plan->get("status")->text()) ? V(result(*plan, pr ? Obj::number(pv) : Obj::none())) : V(*plan->get("result_pct"));
        int i = 1;
        for(auto &a : plan->get("adds")->list) {
          rec["Add_" + std::to_string(i)] = V(*a.get("price")); rec["Add_" + std::to_string(i) + "_Weight"] = V(*a.get("weight"));
          rec["Add_" + std::to_string(i) + "_Filled"] = V(*a.get("filled"));
          i++;
        }
        i = 1;
        for(auto &t : plan->get("targets")->list) {
          rec["Sell_" + std::to_string(i)] = V(*t.get("price")); rec["Sell_" + std::to_string(i) + "_Part"] = V(*t.get("part"));
          rec["Sell_" + std::to_string(i) + "_ETA"] = V(*t.get("eta")); rec["Sell_" + std::to_string(i) + "_Hit"] = V(*t.get("hit"));
          i++;
        }
        std::string ws;
        for(auto &kv : plan->get("warnings")->dict) {
          if(!ws.empty()) ws += " | ";
          ws += kv.second.get("level")->text() + " since " + kv.second.get("since")->text().substr(0, 16) + ": " + kv.second.get("text")->text();
        }
        rec["Warnings"] = py::Value::str(ws);
      }
      out.push_back(rec);
    }
    return out;
  }

  std::vector<py::Row> candidates_frame() {
    std::vector<std::pair<std::string, Row>> rows = res.rows;
    std::stable_sort(rows.begin(), rows.end(), [](const auto &a, const auto &b) {
      double x = a.second.r.get("Score")->num(), y = b.second.r.get("Score")->num();
      if(x != y) return x > y;
      return a.second.r.get("Product")->text() < b.second.r.get("Product")->text();
    });
    std::vector<py::Row> out;
    for(auto &x : rows) {
      py::Row r;
      for(auto &kv : x.second.r.dict) {
        const Obj &o = kv.second;
        switch(o.kind) {
          case Obj::NONE: r[kv.first] = py::Value::null(); break;
          case Obj::BOOL: r[kv.first] = py::Value::boolean(o.b); break;
          case Obj::INT: r[kv.first] = py::Value::integer(o.i); break;
          case Obj::FLOAT: r[kv.first] = py::Value::number(o.f); break;
          default: r[kv.first] = py::Value::str(o.pystr()); break;
        }
      }
      out.push_back(r);
    }
    return out;
  }

  void write_top(Obj &book) {
    std::vector<std::pair<Row *, const Obj *>> items;
    for(auto &p : res.picks) items.push_back({res.row(p), book["active"].get(p)});
    for(auto &kv : book["active"].dict)
      if(std::find(res.picks.begin(), res.picks.end(), kv.first) == res.picks.end()) items.push_back({res.row(kv.first), &kv.second});
    {   // the pages: <key>_top10.inc.html, the open site's copy, the stand-alone page and its archive copy
      std::vector<hp::Item> picks, still;
      for(size_t i = 0; i < items.size(); i++) (i < res.picks.size() ? picks : still).push_back({items[i].first, items[i].second});
      std::string html = hp::render_top(m, picks, still, book["closed"], res.rows, res.failed, res.generated, ctx);
      atomic_write(reports + "/" + m.key + "_top10.inc.html", html);
      if(hp::public_enabled())
        atomic_write(reports + "/" + m.key + "_top10_public.inc.html", hp::render_public_top(m, picks, still, book["closed"], res.generated, res.rows));
      std::string css = std::string(pages::CSS_FILE);
      atomic_write(reports + "/" + m.key + "_top10.html", pages::standalone_page(m.title, html, "../css/" + css, m.description, m.product));
      atomic_write(archive + "/" + m.key + "_top10_" + res.stamp + ".html",
                   pages::standalone_page(m.title + " " + res.generated.substr(0, 16), html, "../../css/" + css, m.description, m.product));
    }
    auto top = levels_frame(items);
    std::string top_csv = top.empty() ? "\n" : cip::to_csv(top, cip::columns_of(top));
    atomic_write(reports + "/" + m.key + "_top10.csv", top_csv);
    atomic_write(archive + "/" + m.key + "_top10_" + res.stamp + ".csv", top_csv);
    auto cand = candidates_frame();
    std::string cand_csv = cand.empty() ? "\n" : cip::to_csv(cand, cip::columns_of(cand));
    atomic_write(reports + "/" + m.key + "_candidates.csv", cand_csv);
    atomic_write(archive + "/" + m.key + "_candidates_" + res.stamp + ".csv", cand_csv);
    long long open_n = 0, wait_n = 0, sell = 0, trim = 0, watch = 0;
    for(auto &kv : book["active"].dict) {
      if(kv.second.get("status")->text() == "OPEN") open_n++;
      if(kv.second.get("status")->text() == "WAITING") wait_n++;
      const Obj *ws = kv.second.get("warnings");
      if(ws) for(auto &w : ws->dict) { std::string lv = w.second.get("level")->text(); sell += lv == "SELL"; trim += lv == "TRIM"; watch += lv == "WATCH"; }
    }
    std::vector<double> results;
    for(auto &p : book["closed"].list) { const Obj *r = p.get("result_pct"); if(r && (r->kind == Obj::FLOAT || r->kind == Obj::INT)) results.push_back(r->num()); }
    Obj s = Obj::new_dict();
    s.set("model", Obj::str(m.key)); s.set("generated", Obj::str(res.generated)); s.set("analyzed", Obj::integer((long long)res.rows.size()));
    s.set("failed", Obj::integer((long long)res.errors())); s.set("too_new", Obj::integer((long long)res.too_new.size()));
    Obj picks = Obj::new_list();
    for(auto &p : res.picks) picks.push(Obj::str(p));
    s.set("top10", picks); s.set("active_plans", Obj::integer((long long)book["active"].dict.size()));
    s.set("open_positions", Obj::integer(open_n)); s.set("waiting_plans", Obj::integer(wait_n));
    Obj wn = Obj::new_dict();
    wn.set("SELL", Obj::integer(sell)); wn.set("TRIM", Obj::integer(trim)); wn.set("WATCH", Obj::integer(watch));
    s.set("warnings", wn);
    s.set("closed_plans", Obj::integer((long long)book["closed"].list.size()));
    long long wins = 0;
    py::Sum sum;
    for(double r : results) { if(r > 0) wins++; sum.add(r); }
    s.set("closed_wins", Obj::integer(wins));
    s.set("closed_avg_pct", results.empty() ? Obj::none() : Obj::number(sum.value() / (double)results.size()));
    atomic_write(reports + "/" + m.key + "_summary.json", clean(s).dumps(1));
  }

  void run_watchlists() {
    std::vector<std::pair<std::string, Obj>> by_user;
    for(auto &wl : watchlists(root)) {
      std::string folder = root + "/profiles/" + wl.user + "/reports/" + m.key;
      std::string book_path = folder + "/" + wl.stem + "_plans.json";
      Obj book = load_book(book_path);
      std::vector<std::string> order = wl.products, uniq;
      for(auto &kv : book["active"].dict) order.push_back(kv.first);
      std::set<std::string> seen;
      for(auto &p : order) if(seen.insert(p).second) uniq.push_back(p);
      for(auto &p : uniq) analyze(p);
      run_book(book, wl.products, true);
      save_book(book_path, book);
      std::string html = hp::render_watchlist(m, wl, res, book, res.generated, ctx, now);
      atomic_write(folder + "/" + wl.stem + ".inc.html", html);
      atomic_write(folder + "/" + wl.stem + ".html", pages::standalone_page(wl.name + " " + m.title, html,
                   "../../../../screeners/" + m.key + "/css/" + pages::CSS_FILE, m.description, m.product));
      std::vector<std::pair<Row *, const Obj *>> items;
      for(auto &p : wl.products) items.push_back({res.row(p), book["active"].get(p)});
      auto lv = levels_frame(items);
      atomic_write(folder + "/" + wl.stem + ".csv", lv.empty() ? "\n" : cip::to_csv(lv, cip::columns_of(lv)));
      Obj e = Obj::new_dict();
      e.set("stem", Obj::str(wl.stem)); e.set("name", Obj::str(wl.name));
      Obj coins = Obj::new_list();
      for(auto &p : wl.products) coins.push(Obj::str(p));
      e.set("coins", coins); e.set("generated", Obj::str(res.generated)); e.set("plans", Obj::integer((long long)book["active"].dict.size()));
      long long buys = 0;
      for(auto &p : wl.products) if(eligible(res.row(p))) buys++;
      e.set("buys", Obj::integer(buys));
      bool f = false;
      for(auto &u : by_user) if(u.first == wl.user) { u.second.push(e); f = true; }
      if(!f) { Obj l = Obj::new_list(); l.push(e); by_user.push_back({wl.user, l}); }
    }
    for(auto &u : by_user) {
      Obj d = Obj::new_dict();
      d.set("user", Obj::str(u.first)); d.set("model", Obj::str(m.key)); d.set("generated", Obj::str(res.generated)); d.set("lists", u.second);
      atomic_write(root + "/profiles/" + u.first + "/reports/" + m.key + "/watchlists.json", d.dumps(1));
    }
  }
};

}  // namespace hold
}  // namespace oca

#endif  // __OCA_HOLD_HOLD_H__
