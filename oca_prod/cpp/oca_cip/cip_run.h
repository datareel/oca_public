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
// cip_run.h: one OCA CIP run (oca_public python/oca_cip/pipeline.py's twin): screen every Coinbase coin, analyze
// the most active, build the day trade top 10 timed to each coin's peak hours, and write the data files under
// $OCA_DATA/screeners/cip (the same names and bytes as the Python):
//
//   reports/cip_daytrade_top10.csv          the day trade top 10 (read by the trader)
//   reports/cip_daytrade_levels_24h.csv     each pick's levels for every block of the 24 hour day
//   reports/cip_candidates.csv              every analyzed coin, best first
//   reports/cip_gainers_<1h|4h|24h>.csv     gainers over each window
//   reports/cip_peak_hours.csv              the market hour-of-week profile
//   reports/cip_market.json                 session, BTC 24h, Fear & Greed, the market peak window
//   reports/archive/cip_<kind>_<stamp>.csv  the candidates, day trade list, levels and universe of each run
//   watchlists/cip_daytrade_top10.txt       the day trade watch list (the previous one to watchlists/archive)
//
// The pages (cip_report.html, the gainers and peak-hours includes, the public copies) come with the page port.
// Market data comes through a MarketSource: live (providers + bar cache + alternative.me) or a recorded replay.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CIP_RUN_H__
#define __OCA_CIP_RUN_H__

#include <sys/stat.h>
#include <unistd.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "bars.h"
#include "daytrade.h"
#include "frame.h"
#include "indicators.h"
#include "oca_clock.h"
#include "peak.h"
#include "providers.h"
#include "signals.h"
#include "universe.h"
#include "cip_pages.h"
#include "cip_public.h"

namespace oca {
namespace cip {

namespace fs = std::filesystem;

// What a CIP run needs from the market data layer
struct MarketSource {
  virtual ~MarketSource() {}
  virtual std::vector<Row> products() = 0;                                     // PRODUCT rows (all quotes asked)
  virtual std::vector<Row> candles(const std::string &product, int hours) = 0;  // CANDLE rows (throws: no data)
  virtual bool book(const std::string &product, Row &out, std::string &err) = 0;
  virtual bool fear_greed(Row &out) = 0;                                        // {date, value, label}
};

// The live source: the providers (data_api order), the bar cache, the products snapshot saved for the market DB
struct LiveSource : MarketSource {
  providers::MarketData &md;
  bars::BarStore store;
  std::vector<std::string> quotes;
  std::string source;      // auto | coinbase | coingecko
  int64_t now;
  LiveSource(providers::MarketData &m, const std::string &var_dir, const std::vector<std::string> &q, const std::string &src,
             int64_t n)
      : md(m), store(m, var_dir), quotes(q), source(src), now(n) {
    store.now = [n]() { return n; };
  }
  std::vector<Row> products() override {
    std::vector<Row> rows;
    std::vector<std::string> order;
    if(source != "auto") order = {source};
    for(auto &q : quotes) {
      auto got = md.products(q, order);
      store.save_products(got);
      rows.insert(rows.end(), got.begin(), got.end());
    }
    return rows;
  }
  std::vector<Row> candles(const std::string &product, int hours) override {
    auto rows = store.candles(product, "ONE_HOUR", now - (int64_t)hours * 3600, now);
    if(rows.empty()) throw std::runtime_error(product + " candles: no data");
    return rows;
  }
  bool book(const std::string &product, Row &out, std::string &err) override {
    try { out = md.book(product, 250, {"coinbase"}); return true; }
    catch(const std::exception &e) { err = e.what(); return false; }
  }
  bool fear_greed(Row &out) override {
    try {
      auto j = nlohmann::json::parse(http::get_body("https://api.alternative.me/fng/", {{"limit", "1"}, {"format", "json"}}));
      if(!j.contains("data") || j["data"].empty()) return false;
      auto &d = j["data"][0];
      int64_t ts = std::stoll(d["timestamp"].get<std::string>());
      out = Row();
      out["date"] = Value::str(records::utc_iso(ts).substr(0, 10));
      out["value"] = Value::integer(std::stoll(d["value"].get<std::string>()));
      out["label"] = Value::str(d.value("value_classification", ""));
      return true;
    } catch(...) { return false; }
  }
};

// A recorded market (automate/tests/cip_run_parity.py writes it): products.jsonl, candles/<P>.jsonl,
// books/<P>.json, fear_greed.json
struct ReplaySource : MarketSource {
  std::string dir;
  explicit ReplaySource(const std::string &d) : dir(d) {}
  std::vector<Row> products() override { return bars::read_lines(dir + "/products.jsonl"); }
  std::vector<Row> candles(const std::string &product, int) override {
    std::string p = dir + "/candles/" + product + ".jsonl";
    if(!fs::exists(p)) throw std::runtime_error(product + " candles: every source failed");
    auto rows = bars::read_lines(p);
    if(rows.empty()) throw std::runtime_error(product + " candles: no data");
    return rows;
  }
  bool book(const std::string &product, Row &out, std::string &err) override {
    std::string p = dir + "/books/" + product + ".json";
    if(!fs::exists(p)) { err = "no recorded book"; return false; }
    std::ifstream in(p);
    std::string line;
    std::getline(in, line);
    out = bars::parse_row(line);
    return true;
  }
  bool fear_greed(Row &out) override {
    std::string p = dir + "/fear_greed.json";
    if(!fs::exists(p)) return false;
    std::ifstream in(p);
    std::string line;
    std::getline(in, line);
    if(line.empty() || line == "null") return false;
    out = bars::parse_row(line);
    return true;
  }
};

struct DataError : std::runtime_error {
  explicit DataError(const std::string &m) : std::runtime_error(m) {}
};

// to_ohlcv: CANDLE rows -> the frame indexed by time (duplicates keep the last, sorted)
inline Frame to_frame_ohlcv(const std::vector<Row> &rows, std::string &source) {
  std::map<int64_t, const Row *> by;
  for(auto &r : rows) by[records::parse_utc(r.s("start"))] = &r;
  Frame f;
  for(auto &kv : by) {
    f.time.push_back(kv.first);
    f.open.push_back(kv.second->f("open")); f.high.push_back(kv.second->f("high")); f.low.push_back(kv.second->f("low"));
    f.close.push_back(kv.second->f("close")); f.volume.push_back(kv.second->f("volume"));
  }
  source = rows.empty() ? "" : rows[0].s("source");
  return f;
}

struct Analyzed {
  Coin coin;
  Profile profile;
};

inline Analyzed analyze_coin(const std::string &product, MarketSource &src, const Settings &st, const Row &snap, int64_t now) {
  std::vector<Row> rows;
  try { rows = src.candles(product, st.hourly_days * 24); }
  catch(const std::exception &e) { throw DataError(e.what()); }
  std::string source;
  Frame h = to_frame_ohlcv(rows, source);
  if((int)h.size() < st.min_bars)
    throw DataError("only " + std::to_string(h.size()) + " hourly bars, need at least " + std::to_string(st.min_bars));
  calculate_indicators(h, true);
  Daily daily = daily_bars(h);
  Analyzed a;
  a.profile = build_profile(h);
  auto windows = peak_windows(a.profile, st.peak_threshold);
  PeakStatus status = window_status(windows, now);
  bool forming = h.time.back() + 3600 > now;
  Row m = measure(h, daily, snap, st, forming);
  Row s = score(m, status, st);
  Row p = plan(m, s, st);
  Row &r = a.coin.r;
  r["Product"] = str(product);
  for(auto &kv : m.kv) r[kv.first] = kv.second;
  r["Peak_Status"] = Value::null();       // a dict in Python (kept in coin.status); dropped from the CSV
  for(auto &kv : s.kv) r[kv.first] = kv.second;
  for(auto &kv : p.kv) r[kv.first] = kv.second;
  r["Reasons"] = str(reasons(m, s, status));
  Row dp = daily_profile(daily, st.daytrade_lookback);
  for(auto &kv : dp.kv) r[kv.first] = kv.second;
  r["Peak_Text"] = str(window_text(status));
  r["Candles_Source"] = str(source);
  const Value *ps = snap.get("Pre_Score"), *vr = snap.get("Volume_Rank");
  r["Pre_Score"] = ps ? *ps : num(NaN);
  r["Volume_Rank"] = vr ? *vr : num(NaN);
  a.coin.status = status;
  for(auto &w : windows) a.coin.windows.push_back({w.start_how, w.hours});
  bool weekend = clock::plan_day(now, clock::parse_hhmm(st.flatten_time)).weekend;
  a.coin.blocks = block_levels(h, h.close.back(), weekend, st.daytrade_lookback);
  for(size_t i = h.size() > 48 ? h.size() - 48 : 0; i < h.size(); i++) a.coin.closes.push_back({h.time[i], h.close[i]});
  return a;
}

inline const std::vector<std::string> &LEAD_COLUMNS() {
  static const std::vector<std::string> v = {"Product", "CIP_Score", "Action", "Direction", "Side", "Close", "Change_1h", "Change_4h",
                                             "Change_24h", "RVOL", "ATR_Pct", "RSI_14", "ADX_14", "Peak_Text", "Entry", "Stop",
                                             "Target_1", "Target_2", "Reasons", "Activity_Score", "Setup_Score", "Direction_Score"};
  return v;
}

inline void atomic_write(const fs::path &path, const std::string &text) {
  fs::create_directories(path.parent_path());
  fs::path tmp = path.parent_path() / ("." + path.filename().string() + "." + std::to_string(getpid()) + ".tmp");
  {
    std::ofstream f(tmp, std::ios::binary);
    f << text;
  }
  chmod(tmp.c_str(), 0644);
  fs::rename(tmp, path);
}

struct RunResult {
  std::string stamp, generated;
  size_t analyzed = 0, universe = 0;
  std::map<std::string, std::string> failed;
  std::vector<Coin> daytrade;
};

inline std::string fmt_local(int64_t t, const char *fmt) {   // '%Y%m%d_%H%M%S' / '%Y-%m-%d %H:%M:%S' in US Eastern
  clock::Local l = clock::to_et(t);
  char b[40];
  if(std::string(fmt) == "stamp") snprintf(b, sizeof(b), "%04d%02u%02u_%02d%02d%02d", l.year, l.month, l.day, l.hour, l.minute, l.second);
  else snprintf(b, sizeof(b), "%04d-%02u-%02u %02d:%02d:%02d", l.year, l.month, l.day, l.hour, l.minute, l.second);
  return b;
}

inline J status_json(const PeakStatus &s) {
  J d = J::dict();
  d.set("state", J::val(Value::str(s.state)));
  if(s.state == "none") return d;
  J w = J::dict();
  w.set("start_how", J::val(Value::integer(s.window.start_how))); w.set("end_how", J::val(Value::integer(s.window.end_how)));
  w.set("hours", J::val(Value::integer(s.window.hours))); w.set("start", J::val(Value::str(s.window.start)));
  w.set("end", J::val(Value::str(s.window.end))); w.set("activity", J::val(Value::number(s.window.activity)));
  w.set("ret_pct", J::val(Value::number(s.window.ret_pct))); w.set("up_frac", J::val(Value::number(s.window.up_frac)));
  d.set("window", w);
  if(s.state == "in") d.set("hours_left", J::val(Value::integer(s.hours_left)));
  else d.set("hours_until", J::val(Value::integer(s.hours_until)));
  return d;
}

inline std::vector<Row> profile_rows(const Profile &p, bool round4) {
  static const char *days[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
  std::vector<Row> rows;
  auto R = [&](double x) { return Value::number(round4 ? np_round(x, 4) : x); };
  for(int k = 0; k < 168; k++) {
    Row r;
    r["how"] = Value::integer(k); r["day"] = Value::str(days[k / 24]); r["hour"] = Value::integer(k % 24);
    r["label"] = Value::str(clock::how_label(k)); r["n"] = Value::integer(p.n[k]);
    r["quote_volume"] = R(p.quote_volume[k]); r["range_pct"] = R(p.range_pct[k]); r["ret_pct"] = R(p.ret_pct[k]);
    r["up_frac"] = R(p.up_frac[k]); r["vol_index"] = R(p.vol_index[k]); r["range_index"] = R(p.range_index[k]);
    r["activity"] = R(p.activity[k]);
    rows.push_back(r);
  }
  return rows;
}

// replace_watchlist: the new list; the previous one to watchlists/archive with # PROC:NO
inline void replace_watchlist(const fs::path &dir, const std::string &name, const std::vector<std::string> &body) {
  fs::path current = dir / name;
  if(fs::exists(current)) {
    std::ifstream in(current);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string old = ss.str();
    std::smatch m;
    std::string stamp;
    std::regex re("^# STAMP:(\\S+)", std::regex::multiline);
    if(std::regex_search(old, m, re)) stamp = m[1];
    else {
      struct stat sb;
      stat(current.c_str(), &sb);
      stamp = fmt_local(sb.st_mtime, "stamp");
    }
    size_t at;
    while((at = old.find("# PROC:YES")) != std::string::npos) old.replace(at, 10, "# PROC:NO");
    atomic_write(dir / "archive" / (current.stem().string() + "_" + stamp + ".txt"), old);
  }
  std::string text;
  for(size_t i = 0; i < body.size(); i++) text += (i ? "\n" : "") + body[i];
  atomic_write(current, text + "\n");
}

// The whole run. log(level, text) is the run log.
inline RunResult run(const std::vector<std::string> &products, const Settings &st, const fs::path &cip_root, MarketSource &src, int64_t now,
                     const std::function<void(const std::string &)> &log) {
  RunResult res;
  res.stamp = fmt_local(now, "stamp");
  res.generated = fmt_local(now, "ts");
  fs::path reports = cip_root / "reports", archive = reports / "archive", watch = cip_root / "watchlists";
  for(auto &d : {reports, archive, watch / "archive", cip_root / "css", cip_root / "validation" / "archive"}) fs::create_directories(d);

  std::vector<Row> snapshot;
  try { snapshot = snapshot_frame(src.products()); }
  catch(const std::exception &e) { log(std::string("no snapshot from any source: ") + e.what()); }
  std::vector<Row> universe = build_universe(snapshot, st);
  res.universe = universe.size();
  std::map<std::string, Row> snaps;
  for(auto &r : universe) snaps.emplace(r.s("Product"), r);
  for(auto &r : snapshot) snaps.emplace(r.s("product_id"), r);      // setdefault
  std::vector<std::string> symbols, order;
  for(auto &p : products) order.push_back(p);
  for(auto &p : st.always) order.push_back(p);
  for(size_t i = 0; i < universe.size() && (int)i < st.candidates; i++) order.push_back(universe[i].s("Product"));
  std::set<std::string> seen;
  for(auto &p : order) if(seen.insert(p).second) symbols.push_back(p);
  std::string source = universe.empty() ? "none" : universe[0].s("source");
  log("run " + res.stamp + ": " + std::to_string(universe.size()) + " coins pass the screen (" + source + "), analyzing " +
      std::to_string(symbols.size()));

  std::vector<Coin> rows;
  std::vector<Profile> profiles;
  for(auto &p : symbols) {
    try {
      auto it = snaps.find(p);
      Row empty;
      Analyzed a = analyze_coin(p, src, st, it == snaps.end() ? empty : it->second, now);
      rows.push_back(a.coin);
      profiles.push_back(a.profile);
    } catch(const DataError &e) {
      res.failed[p] = e.what();
      log(p + ": skipped - " + e.what());
    } catch(const std::exception &e) {
      res.failed[p] = e.what();
      log(p + ": failed: " + e.what());
    }
  }
  res.analyzed = rows.size();
  if(rows.empty()) { log("no coin could be analyzed"); return res; }

  Profile profile = market_profile(profiles);
  // market_state
  Row market;
  market["Session"] = str(clock::primary_session(now));
  J mj = J::dict();
  mj.set("Session", J::val(str(clock::primary_session(now))));
  J sess = J::list();
  for(auto &s : clock::sessions_at(now)) sess.push(J::val(str(s)));
  mj.set("Sessions", sess);
  for(auto &c : rows)
    if(c.r.s("Product") == BTC) {
      market["BTC_Change_24h"] = *c.r.get("Change_24h");
      mj.set("BTC_Change_24h", J::val(*c.r.get("Change_24h")));
      mj.set("BTC_Price", J::val(*c.r.get("Close")));
      break;
    }
  Row fg;
  if(src.fear_greed(fg)) {
    J f = J::dict();
    for(auto &kv : fg.kv) f.set(kv.first, J::val(kv.second));
    mj.set("Fear_Greed", f);
  } else {
    log("Fear & Greed unavailable");
    mj.set("Fear_Greed", J::val(Value::null()));
  }
  auto mwin = peak_windows(profile, st.peak_threshold);
  PeakStatus mstatus = window_status(mwin, now);
  std::string mpeak = window_text(mstatus);
  mj.set("Market_Peak", J::val(str(mpeak.empty() ? "none above the threshold" : mpeak)));
  mj.set("Market_Peak_Status", status_json(mstatus));

  // the candidates, best first (CIP_Score down, Product up), lead columns first
  std::vector<Coin> sorted = rows;
  std::stable_sort(sorted.begin(), sorted.end(), [](const Coin &a, const Coin &b) {
    double x = a.r.f("CIP_Score"), y = b.r.f("CIP_Score");
    if(x != y) return x > y;
    return a.r.s("Product") < b.r.s("Product");
  });
  std::vector<Row> crow;
  for(auto &c : rows) crow.push_back(c.r);        // the column order of DataFrame(rows): first seen, in run order
  std::vector<std::string> all = columns_of(crow), cols;
  std::set<std::string> lead(LEAD_COLUMNS().begin(), LEAD_COLUMNS().end()), drop = {"Peak_Status", "Warnings", "Exit_Rules", "_windows", "_closes", "_blocks"};
  std::set<std::string> have(all.begin(), all.end());
  for(auto &c : LEAD_COLUMNS()) if(have.count(c)) cols.push_back(c);
  for(auto &c : all) if(!lead.count(c) && !drop.count(c)) cols.push_back(c);

  BookFn bookfn = [&](const std::string &p, Row &b, std::string &err) { return src.book(p, b, err); };
  DayTradeList dt = build(rows, st.book ? bookfn : BookFn(), st, now, market, log);
  res.daytrade = dt.keep;
  std::vector<std::string> dt_cols = CSV_COLUMNS();
  std::string dt_csv = to_csv(to_frame(dt.keep), dt_cols);
  atomic_write(reports / "cip_daytrade_top10.csv", dt_csv);
  atomic_write(archive / ("cip_daytrade_top10_" + res.stamp + ".csv"), dt_csv);
  std::string bl_csv = to_csv(blocks_frame(dt.keep), BLOCK_COLUMNS());
  atomic_write(reports / "cip_daytrade_levels_24h.csv", bl_csv);
  atomic_write(archive / ("cip_daytrade_levels_24h_" + res.stamp + ".csv"), bl_csv);

  // gainers: 24 h from the whole universe, 1 h and 4 h from the analyzed coins
  std::string session = clock::primary_session(now);
  std::vector<Row> analyzed;
  for(auto &c : sorted) {
    Row x;
    for(auto &kv : c.r.kv) x[kv.first == "Close" ? "Price" : kv.first] = kv.second;
    x["Session"] = str(session);
    analyzed.push_back(x);
  }
  std::vector<std::pair<std::string, std::vector<Row>>> lists = {
      {"1h", gainers(analyzed, "Change_1h", st.gainers_top, st.gainers_min_change / 4)},
      {"4h", gainers(analyzed, "Change_4h", st.gainers_top, st.gainers_min_change / 2)},
      {"24h", universe_gainers(universe, st.gainers_top, st.gainers_min_change)}};
  for(auto &l : lists) {
    atomic_write(reports / ("cip_gainers_" + l.first + ".csv"), to_csv(l.second, GAINER_COLUMNS()));
    log("gainers " + l.first + ": " + std::to_string(l.second.size()) + " coins");
  }

  static const std::vector<std::string> pcols = {"how", "day", "hour", "label", "n", "quote_volume", "range_pct", "ret_pct",
                                                 "up_frac", "vol_index", "range_index", "activity"};
  atomic_write(reports / "cip_peak_hours.csv", to_csv(profile_rows(profile, true), pcols));
  mj.set("Generated", J::val(str(res.generated)));
  mj.set("Trading_Day", J::val(str(clock::day_string(dt.day))));
  mj.set("Weekend", J::val(Value::boolean(dt.weekend)));
  mj.set("Flatten_Time", J::val(str(st.flatten_time)));
  atomic_write(reports / "cip_market.json", json_dumps(clean(mj), 2));

  std::vector<Row> srows;
  for(auto &c : sorted) srows.push_back(c.r);
  std::string cand = to_csv(srows, cols);
  atomic_write(reports / "cip_candidates.csv", cand);
  atomic_write(archive / ("cip_candidates_" + res.stamp + ".csv"), cand);
  if(!universe.empty()) atomic_write(archive / ("cip_universe_" + res.stamp + ".csv"), to_csv(universe, columns_of(universe)));

  // the pages (report.py, summary.py): the report, the gainers and the peak hours, the stand-alone copies
  {
    using pages::Obj;
    auto obj_of = [](const Value &v) -> Obj {
      switch(v.kind) {
        case Value::BOOL: return Obj::boolean(v.b);
        case Value::INT: return Obj::integer(v.i);
        case Value::FLOAT: return Obj::number(v.f);
        case Value::STR: return Obj::str(v.s);
        default: return Obj::none();
      }
    };
    auto row_obj = [&](const Row &r) { Obj o = Obj::new_dict(); for(auto &kv : r.kv) o.set(kv.first, obj_of(kv.second)); return o; };
    auto coin_obj = [&](const Coin &c) {
      Obj o = row_obj(c.r);
      Obj w = Obj::new_list(), e = Obj::new_list(), win = Obj::new_list(), cl = Obj::new_list(), bl = Obj::new_list();
      for(auto &x : c.warnings) w.push(Obj::str(x));
      for(auto &x : c.exit_rules) e.push(Obj::str(x));
      for(auto &x : c.windows) { Obj p = Obj::new_list(); p.push(Obj::integer(x.first)); p.push(Obj::integer(x.second)); win.push(p); }
      for(auto &x : c.closes) { Obj p = Obj::new_list(); p.push(Obj::integer(x.first)); p.push(Obj::number(x.second)); cl.push(p); }
      for(auto &b : c.blocks) bl.push(row_obj(b));
      o.set("Warnings", w); o.set("Exit_Rules", e); o.set("_windows", win); o.set("_closes", cl); o.set("_blocks", bl);
      Obj ps = Obj::new_dict();
      ps.set("state", Obj::str(c.status.state));
      if(c.status.state == "in") ps.set("hours_left", Obj::integer(c.status.hours_left));
      else if(c.status.state == "next") ps.set("hours_until", Obj::integer(c.status.hours_until));
      o.set("Peak_Status", ps);
      return o;
    };
    std::vector<Obj> keep, ranked;
    for(auto &c : dt.keep) keep.push_back(coin_obj(c));
    for(auto &c : sorted) ranked.push_back(coin_obj(c));
    Obj mk = Obj::new_dict();
    mk.set("Session", Obj::str(clock::primary_session(now)));
    for(auto &c : rows) if(c.r.s("Product") == BTC) { mk.set("BTC_Change_24h", obj_of(*c.r.get("Change_24h"))); break; }
    if(!fg.kv.empty()) mk.set("Fear_Greed", row_obj(fg));
    mk.set("Market_Peak", Obj::str(mpeak.empty() ? "none above the threshold" : mpeak));
    pages::HeatProfile hp{profile.n, profile.activity};
    std::vector<pages::WindowRow> wrows;
    for(auto &w : mwin) wrows.push_back({w.start, w.end, w.hours, w.activity, w.up_frac});
    int now_how = clock::hour_of_week(now);
    for(auto &l : lists) {
      std::vector<Obj> gl;
      for(auto &r : l.second) gl.push_back(row_obj(r));
      atomic_write(reports / ("cip_gainers_" + l.first + ".inc.html"), pages::render_gainers(gl, l.first, res.generated));
    }
    atomic_write(reports / "cip_peak_hours.inc.html", pages::render_peak_hours(hp, wrows, now_how, res.generated, profiles.size()));
    std::string feed = source == "coinbase" ? "Coinbase" : source == "coingecko" ? "a public data aggregator" : "a market-data provider";
    std::string note = !universe.empty() ? std::to_string(universe.size()) + " coins screened from " + feed + ", " + std::to_string(rows.size()) + " analyzed"
                                         : std::to_string(rows.size()) + " requested coins analyzed";
    std::string frag = pages::render_report(ranked, res.generated, note, keep, dt.day, dt.label, dt.weekend, st.flatten_time, mk, hp, now_how, now);
    atomic_write(reports / "cip_report.inc.html", frag);
    atomic_write(reports / "cip_report.html", pages::standalone_page(pages::CIP_TITLE, frag, std::string("../css/") + pages::CSS_FILE, pages::CIP_DESCRIPTION));
    atomic_write(archive / ("cip_report_" + res.stamp + ".html"),
                 pages::standalone_page(std::string(pages::CIP_TITLE) + " " + res.generated.substr(0, 16), frag, std::string("../../css/") + pages::CSS_FILE, pages::CIP_DESCRIPTION));
    atomic_write(cip_root / "css" / pages::CSS_FILE, pages::stylesheet_text());
    if(pages::pub::enabled()) {     // the open website's copies: OCA's own analysis only (cip_public.h)
      auto done = pages::pub::write_all(reports.string(), now, res.generated, [](const std::string &p, const std::string &t) { atomic_write(p, t); }, log);
      std::string d;
      for(auto &x : done) d += (d.empty() ? "" : " ") + x;
      log("public copies: " + d);
    }
  }

  // the watch list
  std::vector<std::string> lines = {"# NAME:CIP Day Trade Top 10 " + clock::day_string(dt.day), "# PROC:YES", "# STAMP:" + res.stamp,
                                    "# Written by oca_cip_analyzer.py. Not financial advice."};
  for(auto &c : dt.keep) {
    const Row &r = c.r;
    std::string l = r.s("Product") + "  # buy " + pstr(r.get("Buy_Start")) + " / add " + pstr(r.get("Add_Price")) + ", stop " +
                    pstr(r.get("Stop_Exit")) + ", targets ";
    for(int i = 1; i <= 4; i++) l += (i > 1 ? " " : "") + pstr(r.get("Sell_Target_" + std::to_string(i)));
    if(!r.s("Entry_Window").empty()) l += ", peak " + r.s("Entry_Window");
    lines.push_back(l);
  }
  replace_watchlist(watch, "cip_daytrade_top10.txt", lines);
  log("run " + res.stamp + " finished: " + std::to_string(rows.size()) + " analyzed, " + std::to_string(res.failed.size()) + " failed");
  return res;
}

}  // namespace cip
}  // namespace oca

#endif  // __OCA_CIP_RUN_H__
