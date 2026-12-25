// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/08/2026
// Date Last Modified: 12/09/2026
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
// oca_winter: the winter book (owner 12/08: "lets get all fixes build, testing and installed today"), two setups on the
// coins with a Coinbase perpetual future, traded on a virtual perps account with perps fees, held past midnight:
//
//   trend_short  the last closed hourly bar under its 24 and 72 hour averages and down trend_drop_pct over 24 hours:
//                short at the next price, out after trend_hold_h hours or at the stop trend_stop_pct over the entry
//   flush_long   down flush_drop_pct over 4 hours: long at the next price, out after flush_hold_h hours or at the
//                stop flush_stop_pct under the entry
//
// The 12/08 profitability review scanned these on 50 days of hourly candles (10/20-12/08): +0.42% / +1.14% (trend
// short) and +1.39% / +2.81% (flush long) a trade after 0.1% fees, before / after 11/20. Virtual only; it measures.
//
//   oca_winter cycle|status [--now UNIX]
//
// AI shorts (12/09): on a core whose trading/trade_settings.json has ai_shorts true (the owner's switch), the newest
// applied trade plan of the core's AI (agent/<day>/decisions.jsonl) may name shorts {product, side "short", sell, stop,
// target, dollars, hold_hours} on the perpetual coins. Each opens in this book (setup ai_short) when a closed 5 minute
// bar after the plan trades at the sell price, then works its stop and its target (and hold_hours when given); a newer
// plan that names an open short again moves its stop and target, and {side "short", cover true} covers it at the next
// price. The agent's KILL file stops new AI shorts; its policy cap max_position_dollars caps a short's size.
//
// Reads   $OCA_DATA/var/oca_market/candles/ONE_HOUR/<day>/<P>.jsonl and FIVE_MINUTE (market_follow's bar cache),
//         $OCA_DATA/var/oca_market/futures/<day>.jsonl (the perpetuals), $OCA_DATA/trading/winter_settings.json,
//         trading/trade_settings.json (ai_shorts), agent/<day>/decisions.jsonl, agent/policy.json, agent/KILL
// Writes  $OCA_DATA/trading/coinbase/virtual_winter/{account.json,<day>.jsonl}
// ----------------------------------------------------------- //

#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_common/oca_main_guard.h"
#include "nlohmann/json.hpp"
#include "oca_clock.h"
#include "oca_env.h"

namespace fs = std::filesystem;
using json = nlohmann::ordered_json;
using namespace oca;

struct Settings {
  bool enabled = true;
  double start_cash = 25000, trade_dollars = 2000, fee_pct = 0.05, slippage_pct = 0.05;
  int max_open = 6;
  bool trend_short = true, flush_long = true;
  double trend_drop_pct = 3, trend_stop_pct = 5, flush_drop_pct = 6, flush_stop_pct = 10;
  int trend_hold_h = 24, flush_hold_h = 12;
  std::set<std::string> skip = {"PAXG"};     // gold, not crypto
  // leverage signals (12/08 early-signals study; all off by default): the perps' open interest and funding from
  // var/oca_market/futures. oi_flush_filter: the flush long also needs open interest down over 24 hours (longs flushed
  // out, not shorts piling in). Coinbase reports perp open interest about once a day, so this is the newest daily
  // change. funding_short: funding >= funding_z standard deviations over its 72 hour mean (crowded longs): short.
  // Replay 11/20-12/08 (24 perps, next-bar entry, perps fees): flush_long 72 trades +2.5%/trade, with the OI filter
  // 48 trades +2.8%; funding_short 95 trades +0.6%. Shorts on an open interest jump and a long on "24h -6% with OI
  // down" did not pay (+0.5% and -2.5%/trade) and are not offered.
  bool oi_flush_filter = false, funding_short = false;
  double funding_z = 2;
  int funding_hold_h = 24;
  double funding_stop_pct = 6;
};

static Settings load_settings(const std::string &path) {
  Settings s;
  if(!fs::exists(path)) return s;
  std::ifstream in(path);
  json j = json::parse(in);
  auto D = [&](const char *k, double &v) { if(j.contains(k)) v = j[k].get<double>(); };
  auto I = [&](const char *k, int &v) { if(j.contains(k)) v = j[k].get<int>(); };
  auto B = [&](const char *k, bool &v) { if(j.contains(k)) v = j[k].get<bool>(); };
  B("enabled", s.enabled); D("start_cash", s.start_cash); D("trade_dollars", s.trade_dollars); D("fee_pct", s.fee_pct);
  D("slippage_pct", s.slippage_pct); I("max_open", s.max_open); B("trend_short", s.trend_short); B("flush_long", s.flush_long);
  D("trend_drop_pct", s.trend_drop_pct); D("trend_stop_pct", s.trend_stop_pct); D("flush_drop_pct", s.flush_drop_pct);
  D("flush_stop_pct", s.flush_stop_pct); I("trend_hold_h", s.trend_hold_h); I("flush_hold_h", s.flush_hold_h);
  if(j.contains("skip")) { s.skip.clear(); for(auto &x : j["skip"]) s.skip.insert(x.get<std::string>()); }
  B("oi_flush_filter", s.oi_flush_filter); B("funding_short", s.funding_short); D("funding_z", s.funding_z);
  I("funding_hold_h", s.funding_hold_h); D("funding_stop_pct", s.funding_stop_pct);
  return s;
}

struct Bar { int64_t t; double o, h, l, c; };

static int64_t parse_utc(const std::string &s) {     // YYYY-MM-DDTHH:MM:SSZ
  int y, mo, d, hh, mm, ss;
  if(sscanf(s.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &hh, &mm, &ss) != 6) return 0;
  return clock::days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + hh * 3600 + mm * 60 + ss;
}

// the bars of one coin from the day folders of the last `days` OCA days, by start time
static std::vector<Bar> load_bars(const std::string &dir, const std::string &product, int64_t now, int days) {
  std::map<int64_t, Bar> by;
  int64_t today = clock::oca_day(now);
  for(int64_t d = today - days; d <= today + 1; d++) {
    std::string f = dir + "/" + clock::day_string(d) + "/" + product + ".jsonl";
    if(!fs::exists(f)) continue;
    std::ifstream in(f);
    std::string line;
    while(std::getline(in, line)) {
      if(line.empty()) continue;
      try {
        json j = json::parse(line);
        Bar b{parse_utc(j["start"].get<std::string>()), j["open"].get<double>(), j["high"].get<double>(), j["low"].get<double>(),
              j["close"].get<double>()};
        if(b.t) by[b.t] = b;
      } catch(...) {}
    }
  }
  std::vector<Bar> out;
  for(auto &kv : by) out.push_back(kv.second);
  return out;
}

// the perpetual roots (BTC, ETH ...) of the newest futures day file
static std::vector<std::string> perp_roots(const std::string &dir, int64_t now) {
  std::set<std::string> roots;
  int64_t today = clock::oca_day(now);
  for(int64_t d = today; d >= today - 3 && roots.empty(); d--) {
    std::string f = dir + "/" + clock::day_string(d) + ".jsonl";
    if(!fs::exists(f)) continue;
    std::ifstream in(f);
    std::string line;
    while(std::getline(in, line)) {
      try {
        json j = json::parse(line);
        if(j.value("perpetual", false) && j.contains("root") && !j.value("trading_disabled", false)) {
          std::string r = j["root"].get<std::string>();
          if(r.rfind("CDE", 0) != 0) roots.insert(r);
        }
      } catch(...) {}
    }
  }
  return std::vector<std::string>(roots.begin(), roots.end());
}

// the perpetuals' hourly open interest and funding (the newest snapshot of each hour), per root, last `days` OCA days
struct PerpHour { double oi = NAN, funding = NAN; };
using PerpSeries = std::map<std::string, std::map<int64_t, PerpHour>>;
static PerpSeries perp_series(const std::string &dir, int64_t now, int days) {
  PerpSeries out;
  int64_t today = clock::oca_day(now);
  for(int64_t d = today - days; d <= today + 1; d++) {
    std::string f = dir + "/" + clock::day_string(d) + ".jsonl";
    if(!fs::exists(f)) continue;
    std::ifstream in(f);
    std::string line;
    while(std::getline(in, line)) {
      if(line.find("\"perpetual\": true") == std::string::npos && line.find("\"perpetual\":true") == std::string::npos) continue;
      try {
        json j = json::parse(line);
        std::string r = j.value("root", "");
        int64_t t = parse_utc(j.value("timestamp_utc", ""));
        if(r.empty() || !t || t > now) continue;
        PerpHour &h = out[r][t / 3600 * 3600];
        if(j.contains("open_interest") && j["open_interest"].is_number()) h.oi = j["open_interest"].get<double>();
        if(j.contains("funding_rate") && j["funding_rate"].is_number()) h.funding = j["funding_rate"].get<double>();
      } catch(...) {}     // NaN funding (dated futures) parses as an error: skipped
    }
  }
  return out;
}
// the value at hour t (or the newest hour before it, within 2 hours)
static const PerpHour *perp_at(const std::map<int64_t, PerpHour> &m, int64_t t) {
  auto it = m.upper_bound(t);
  if(it == m.begin()) return nullptr;
  --it;
  return t - it->first <= 7200 ? &it->second : nullptr;
}
struct PerpRead { bool have = false; double oi4 = NAN, oi24 = NAN, funding = NAN, funding_z = NAN; };
static PerpRead perp_read(const PerpSeries &ps, const std::string &root, int64_t t) {
  PerpRead r;
  auto it = ps.find(root);
  if(it == ps.end()) return r;
  const PerpHour *now = perp_at(it->second, t), *h4 = perp_at(it->second, t - 4 * 3600), *h24 = perp_at(it->second, t - 24 * 3600);
  if(!now) return r;
  r.have = true;
  if(h4 && h4->oi > 0 && now->oi == now->oi) r.oi4 = now->oi / h4->oi - 1;
  if(h24 && h24->oi > 0 && now->oi == now->oi) r.oi24 = now->oi / h24->oi - 1;
  r.funding = now->funding;
  std::vector<double> f;
  for(auto &kv : it->second) if(kv.first <= t && kv.first > t - 72 * 3600 && kv.second.funding == kv.second.funding) f.push_back(kv.second.funding);
  if(f.size() >= 24 && r.funding == r.funding) {
    double m = 0, v = 0;
    for(double x : f) m += x;
    m /= f.size();
    for(double x : f) v += (x - m) * (x - m);
    double sd = std::sqrt(v / (f.size() - 1));
    if(sd > 0) r.funding_z = (r.funding - m) / sd;
  }
  return r;
}

static std::string iso_et(int64_t t) {
  clock::Local l = clock::to_et(t);
  char b[32];
  snprintf(b, sizeof(b), "%sT%02d:%02d:%02d", l.date().c_str(), l.hour, l.minute, l.second);
  return b;
}

// the AI's shorts: the newest applied trade plan of the OCA day (agent/<day>/decisions.jsonl)
struct AiPlan {
  bool on = false, killed = false;
  std::string plan_time;                // ET "YYYY-MM-DDTHH:MM:SS"
  int64_t plan_t = 0;                   // the same in unix seconds
  double max_position_dollars = 0;      // the agent's policy cap (0 = none)
  std::vector<json> shorts;             // {product, sell, stop, target, dollars?, hold_hours?, reason}
  std::set<std::string> covers;
};
static int64_t et_text_utc(const std::string &t) {
  int y, mo, d, hh, mm, ss;
  if(sscanf(t.c_str(), "%d-%d-%dT%d:%d:%d", &y, &mo, &d, &hh, &mm, &ss) != 6) return 0;
  return clock::et_to_utc(y, (unsigned)mo, (unsigned)d, hh, mm, ss);
}
static AiPlan load_ai_plan(const std::string &data, int64_t now) {
  AiPlan a;
  try {
    std::ifstream ts(data + "/trading/trade_settings.json");
    if(ts) { json j = json::parse(ts); a.on = j.contains("ai_shorts") && j["ai_shorts"].is_boolean() && j["ai_shorts"].get<bool>(); }
  } catch(...) { a.on = false; }
  if(!a.on) return a;
  a.killed = fs::exists(data + "/agent/KILL");
  try {
    std::ifstream pf(data + "/agent/policy.json");
    if(pf) {
      json j = json::parse(pf);
      if(j.contains("caps") && j["caps"].is_object() && j["caps"].contains("max_position_dollars") && j["caps"]["max_position_dollars"].is_number())
        a.max_position_dollars = j["caps"]["max_position_dollars"].get<double>();
    }
  } catch(...) {}
  std::ifstream in(data + "/agent/" + clock::day_string(clock::oca_day(now)) + "/decisions.jsonl");
  std::string line;
  json last;
  std::vector<json> plans;              // every applied plan of the day, oldest first (12/21: an order's working time)
  while(std::getline(in, line)) {
    json j = json::parse(line, nullptr, false);
    if(j.is_object() && j.value("point", "") == "trade_plan" && j.value("status", "") == "applied" &&
       et_text_utc(j.value("time", "")) <= now) { last = j; plans.push_back(j); }   // <= now: a replay sees only the plans so far
  }
  if(!last.is_object()) return a;
  a.plan_time = last.value("time", "");
  a.plan_t = et_text_utc(a.plan_time);
  if(last.contains("entries") && last["entries"].is_array())
    for(auto &e : last["entries"]) {
      if(!e.is_object() || e.value("side", "") != "short" || !e.contains("product") || !e["product"].is_string()) continue;
      if(e.value("cover", false)) { a.covers.insert(e["product"].get<std::string>()); continue; }
      bool ok = true;
      for(const char *k : {"sell", "stop", "target"}) if(!e.contains(k) || !e[k].is_number() || !(e[k].get<double>() > 0)) ok = false;
      if(!(ok && e["target"].get<double>() < e["sell"].get<double>() && e["sell"].get<double>() < e["stop"].get<double>())) continue;
      // 12/21 fix: the order works from the first plan of the unbroken run of plans that name the same coin at the same
      // sell price (before, only a bar starting after the NEWEST plan counted, so with a plan every 5 minutes a limit
      // sell almost never filled: 284 plans with entries 12/10-12/15, one fill); a new price starts a new order
      std::string prod = e["product"].get<std::string>();
      double sell = e["sell"].get<double>();
      std::string since = a.plan_time;
      for(size_t i = plans.size() - 1; i-- > 0;) {
        bool same = false;
        if(plans[i].contains("entries") && plans[i]["entries"].is_array())
          for(auto &x : plans[i]["entries"])
            if(x.is_object() && x.value("side", "") == "short" && x.value("product", "") == prod && !x.value("cover", false) && x.contains("sell") &&
               x["sell"].is_number() && std::fabs(x["sell"].get<double>() - sell) <= 1e-9 * std::max(1.0, std::fabs(sell))) same = true;
        if(!same) break;
        since = plans[i].value("time", since);
      }
      e["since_t"] = et_text_utc(since);
      a.shorts.push_back(e);
    }
  return a;
}

struct Book {
  std::string dir;
  json acct;
  void load(double start_cash) {
    fs::create_directories(dir);
    std::string f = dir + "/account.json";
    if(fs::exists(f)) { std::ifstream in(f); acct = json::parse(in); }
    else acct = {{"created", ""}, {"start_cash", start_cash}, {"cash", start_cash}, {"realized", 0.0}, {"fees", 0.0}, {"trades", 0},
                 {"wins", 0}, {"positions", json::object()}, {"last_eval", json::object()}};
  }
  void save() const {
    std::string f = dir + "/account.json", tmp = f + ".tmp";
    { std::ofstream o(tmp); o << acct.dump(1) << "\n"; }
    fs::rename(tmp, f);
  }
  void log(int64_t now, const std::string &event, json data) const {
    json r = {{"time", iso_et(now)}, {"event", event}};
    for(auto it = data.begin(); it != data.end(); ++it) r[it.key()] = it.value();
    std::ofstream o(dir + "/" + clock::day_string(clock::oca_day(now)) + ".jsonl", std::ios::app);
    o << r.dump() << "\n";
  }
};

static double sma(const std::vector<Bar> &b, size_t i, int n) {     // the mean close of the n bars before bar i
  double s = 0;
  for(size_t k = i - n; k < i; k++) s += b[k].c;
  return s / n;
}

static std::string cycle(const Settings &s, Book &book, const std::string &candles, const std::string &futures, int64_t now, const AiPlan &ai) {
  std::ostringstream out;
  // ai_done (the plan time each AI short came from) before the references below: a new key of an ordered_json moves
  // the others
  if(ai.on && (!book.acct.contains("ai_done") || !book.acct["ai_done"].is_object())) book.acct["ai_done"] = json::object();
  json &pos = book.acct["positions"];
  json &last_eval = book.acct["last_eval"];
  // 12/21 ai_closed_at (each coin's last AI short close) in a copy until the save: writing its first key into book.acct
  // here would move pos and last_eval (12/24 fix: the exits wrote it while holding them; the file is the same as before)
  json closed_at = book.acct.contains("ai_closed_at") ? book.acct.at("ai_closed_at") : json::object();
  bool closed_at_changed = false;
  int closed = 0, opened = 0;
  double fee = s.fee_pct / 100, slip = s.slippage_pct / 100;
  // exits first: the stop on the closed 5 minute bars since the entry, else the time limit at the last price
  std::vector<std::string> keys;
  for(auto it = pos.begin(); it != pos.end(); ++it) keys.push_back(it.key());
  for(auto &k : keys) {
    json p = pos[k];
    std::string product = p["product"].get<std::string>();
    bool ai_short = p.value("setup", "") == "ai_short";
    // an AI short its newer plan names again: the plan's stop, target and hold from the plan's time on
    if(ai_short && ai.on && ai.plan_t > p.value("check_from_utc", p["opened_utc"].get<int64_t>()))
      for(auto &e : ai.shorts) {
        if(e["product"] != product) continue;
        // a newer plan naming the open short again is that short, not a new entry once this one closes
        book.acct["ai_done"][product] = ai.plan_time;
        if(e["stop"] != p["stop"] || e["target"] != p["target"]) {
          p["stop"] = e["stop"]; p["target"] = e["target"]; p["check_from_utc"] = ai.plan_t; p["plan_time"] = ai.plan_time;
          if(e.contains("hold_hours")) { p["until_utc"] = p["opened_utc"].get<int64_t>() + (int64_t)std::llround(e["hold_hours"].get<double>() * 3600); p["until"] = iso_et(p["until_utc"].get<int64_t>()); }
          pos[k] = p;
          book.log(now, "moved", {{"product", product}, {"setup", "ai_short"}, {"stop", p["stop"]}, {"target", p["target"]}, {"plan_time", ai.plan_time}});
        }
      }
    int side = p["side"].get<std::string>() == "short" ? -1 : 1;
    double entry = p["entry"].get<double>(), qty = p["qty"].get<double>(), stop = p["stop"].get<double>();
    double target = p.contains("target") && p["target"].is_number() ? p["target"].get<double>() : 0;
    int64_t opened_t = p["opened_utc"].get<int64_t>(), until = p["until_utc"].get<int64_t>();
    int64_t from_t = p.value("check_from_utc", opened_t);
    auto bars = load_bars(candles + "/FIVE_MINUTE", product, now, 2);
    double exit = NAN;
    std::string how;
    double last = NAN;
    for(auto &b : bars) {
      if(b.t + 300 > now || b.t < from_t) continue;
      last = b.c;
      if(side < 0 && b.h >= stop) { exit = std::max(stop, b.o) * (1 + slip); how = "stop"; break; }
      if(side > 0 && b.l <= stop) { exit = std::min(stop, b.o) * (1 - slip); how = "stop"; break; }
      if(target > 0 && side < 0 && b.l <= target) { exit = std::min(target, b.o); how = "target"; break; }     // a resting limit
      if(target > 0 && side > 0 && b.h >= target) { exit = std::max(target, b.o); how = "target"; break; }
    }
    if(std::isnan(exit) && ai_short && ai.on && ai.covers.count(product) && ai.plan_t > from_t && !std::isnan(last)) {
      exit = last * (1 - side * slip); how = "cover";
    }
    if(std::isnan(exit) && until > 0 && now >= until && !std::isnan(last)) { exit = last * (1 - side * slip); how = "time"; }
    if(std::isnan(exit)) continue;
    double gross = side * qty * (exit - entry), f = qty * exit * fee, net = gross - f - p["entry_fee"].get<double>();
    book.acct["cash"] = book.acct["cash"].get<double>() + p["margin"].get<double>() + gross - f;
    book.acct["realized"] = book.acct["realized"].get<double>() + net;
    book.acct["fees"] = book.acct["fees"].get<double>() + f;
    book.acct["trades"] = book.acct["trades"].get<int>() + 1;
    if(net > 0) book.acct["wins"] = book.acct["wins"].get<int>() + 1;
    if(p.value("setup", "") == "ai_short") { closed_at[product] = now; closed_at_changed = true; }   // 12/21: a reopen needs a later bar
    book.log(now, "closed", {{"product", product}, {"setup", p["setup"]}, {"side", p["side"]}, {"how", how}, {"entry", entry},
                             {"price", exit}, {"qty", qty}, {"gross", gross}, {"fee", f}, {"net", net},
                             {"opened", p.value("opened", std::string())}, {"reason", p.value("reason", std::string())}});   // 12/21: the AI's learning DB
    pos.erase(k);
    closed++;
  }
  // entries: each coin's newest closed hourly bar, once
  PerpSeries ps;
  bool ps_loaded = false;
  for(auto &root : perp_roots(futures, now)) {
    if(s.skip.count(root)) continue;
    std::string product = root + "-USD";
    auto h = load_bars(candles + "/ONE_HOUR", product, now, 5);
    while(!h.empty() && h.back().t + 3600 > now) h.pop_back();
    if(h.size() < 74) continue;
    size_t i = h.size() - 1;
    std::string stamp = std::to_string(h[i].t);
    if(last_eval.contains(product) && last_eval[product].get<std::string>() == stamp) continue;
    last_eval[product] = stamp;
    if(now - (h[i].t + 3600) > 3 * 3600) continue;     // stale bars: no entry on old news
    if(pos.contains(product)) continue;
    double c = h[i].c, r24 = c / h[i - 24].c - 1, r4 = c / h[i - 4].c - 1;
    std::string setup;
    int side = 0;
    double stop_pct = 0;
    int hold = 0;
    PerpRead pr;
    if(s.oi_flush_filter || s.funding_short) {
      if(!ps_loaded) { ps = perp_series(futures, now, 4); ps_loaded = true; }
      pr = perp_read(ps, root, h[i].t + 3600);
    }
    bool oi_down24 = pr.oi24 == pr.oi24 && pr.oi24 < 0;
    if(s.trend_short && c < sma(h, i, 24) && c < sma(h, i, 72) && r24 < -s.trend_drop_pct / 100) {
      setup = "trend_short"; side = -1; stop_pct = s.trend_stop_pct; hold = s.trend_hold_h;
    } else if(s.flush_long && r4 <= -s.flush_drop_pct / 100 && (!s.oi_flush_filter || oi_down24)) {
      setup = "flush_long"; side = 1; stop_pct = s.flush_stop_pct; hold = s.flush_hold_h;
    } else if(s.funding_short && pr.funding_z == pr.funding_z && pr.funding_z >= s.funding_z) {
      setup = "funding_short"; side = -1; stop_pct = s.funding_stop_pct; hold = s.funding_hold_h;
    }
    if(!side) {
      if(s.flush_long && s.oi_flush_filter && r4 <= -s.flush_drop_pct / 100 && !oi_down24)
        book.log(now, "refused", {{"product", product}, {"setup", "flush_long"}, {"why", "open interest not down over 24h (shorts piling in, not a flush)"},
                                  {"oi24_pct", pr.oi24 == pr.oi24 ? json(100 * pr.oi24) : json(nullptr)}});
      continue;
    }
    int own = 0;                                          // the AI's shorts have their own sizes, not this cap
    for(auto it = pos.begin(); it != pos.end(); ++it) if(it.value().value("setup", "") != "ai_short") own++;
    if(own >= s.max_open) {
      book.log(now, "refused", {{"product", product}, {"setup", setup}, {"why", std::to_string(s.max_open) + " positions open"}});
      continue;
    }
    // the next price: the newest closed 5 minute bar's close (the bar after the signal bar)
    auto m5 = load_bars(candles + "/FIVE_MINUTE", product, now, 1);
    double px = NAN;
    for(auto &b : m5) if(b.t + 300 <= now && b.t >= h[i].t + 3600) px = b.c;
    if(std::isnan(px)) { last_eval.erase(product); continue; }     // no fresh price yet: look again next cycle
    double entry = px * (1 + side * slip), qty = s.trade_dollars / entry, f = qty * entry * fee;
    double margin = s.trade_dollars;
    if(book.acct["cash"].get<double>() < margin + f) {
      book.log(now, "refused", {{"product", product}, {"setup", setup}, {"why", "not enough cash"}});
      continue;
    }
    double stop = entry * (1 - side * stop_pct / 100);
    book.acct["cash"] = book.acct["cash"].get<double>() - margin - f;
    book.acct["fees"] = book.acct["fees"].get<double>() + f;
    pos[product] = {{"product", product}, {"setup", setup}, {"side", side < 0 ? "short" : "long"}, {"entry", entry}, {"qty", qty},
                    {"stop", stop}, {"margin", margin}, {"entry_fee", f}, {"opened", iso_et(now)}, {"opened_utc", now},
                    {"until_utc", now + hold * 3600}, {"until", iso_et(now + hold * 3600)}, {"signal_bar", iso_et(h[i].t)},
                    {"r24_pct", 100 * r24}, {"r4_pct", 100 * r4}};
    if(pr.have) {
      json &pp = pos[product];
      if(pr.oi4 == pr.oi4) pp["oi4_pct"] = 100 * pr.oi4;
      if(pr.oi24 == pr.oi24) pp["oi24_pct"] = 100 * pr.oi24;
      if(pr.funding == pr.funding) pp["funding"] = pr.funding;
      if(pr.funding_z == pr.funding_z) pp["funding_z"] = pr.funding_z;
    }
    book.log(now, "opened", pos[product]);
    opened++;
  }
  // the AI's shorts (12/09): a limit sell at the plan's price, filled by a closed 5 minute bar after the plan
  int ai_opened = 0;
  if(ai.on && !ai.killed && !ai.shorts.empty()) {
    json &done = book.acct["ai_done"];
    std::set<std::string> roots;
    for(auto &r : perp_roots(futures, now)) roots.insert(r);
    for(auto &e : ai.shorts) {
      std::string product = e["product"].get<std::string>();
      if(pos.contains(product)) continue;
      if(done.contains(product) && done[product].get<std::string>() == ai.plan_time) continue;
      std::string root = product.size() > 4 && product.substr(product.size() - 4) == "-USD" ? product.substr(0, product.size() - 4) : "";
      if(root.empty() || !roots.count(root)) {
        done[product] = ai.plan_time;
        book.log(now, "refused", {{"product", product}, {"setup", "ai_short"}, {"why", "no Coinbase perpetual future"}, {"plan_time", ai.plan_time}});
        continue;
      }
      double sell = e["sell"].get<double>();
      double px = NAN;
      int64_t fill_t = 0;
      for(auto &b : load_bars(candles + "/FIVE_MINUTE", product, now, 1)) {
        int64_t since_t = e.value("since_t", ai.plan_t);
        if(closed_at.is_object() && closed_at.contains(product))   // never a bar from before the last close
          since_t = std::max(since_t, closed_at[product].get<int64_t>());
        if(b.t < since_t || b.t + 300 > now || b.h < sell) continue;
        px = b.o >= sell ? b.o * (1 - slip) : sell;      // a gap over the sell price fills at the open (less slippage)
        fill_t = b.t + 300;
        break;
      }
      if(std::isnan(px)) continue;                       // not there yet: the order works while the plan stands
      double dollars = e.contains("dollars") && e["dollars"].is_number() ? e["dollars"].get<double>()
                       : ai.max_position_dollars > 0 ? ai.max_position_dollars : s.trade_dollars;
      if(ai.max_position_dollars > 0) dollars = std::min(dollars, ai.max_position_dollars);
      double qty = dollars / px, f = qty * px * fee;
      done[product] = ai.plan_time;
      if(book.acct["cash"].get<double>() < dollars + f) {
        book.log(now, "refused", {{"product", product}, {"setup", "ai_short"}, {"why", "not enough cash"}, {"plan_time", ai.plan_time}});
        continue;
      }
      book.acct["cash"] = book.acct["cash"].get<double>() - dollars - f;
      book.acct["fees"] = book.acct["fees"].get<double>() + f;
      int64_t until = e.contains("hold_hours") ? fill_t + (int64_t)std::llround(e["hold_hours"].get<double>() * 3600) : 0;
      pos[product] = {{"product", product}, {"setup", "ai_short"}, {"side", "short"}, {"entry", px}, {"qty", qty},
                      {"stop", e["stop"]}, {"target", e["target"]}, {"margin", dollars}, {"entry_fee", f}, {"opened", iso_et(fill_t)},
                      {"opened_utc", fill_t}, {"until_utc", until}, {"until", until ? iso_et(until) : std::string()},
                      {"plan_time", ai.plan_time}, {"sell", sell}, {"reason", e.value("reason", "")}};
      book.log(now, "opened", pos[product]);
      opened++;
      ai_opened++;
    }
  }
  size_t n_open = pos.size();
  if(closed_at_changed) book.acct["ai_closed_at"] = closed_at;    // pos and last_eval are not used after this
  book.save();
  out << "winter: " << opened << " opened" << (ai_opened ? " (" + std::to_string(ai_opened) + " AI shorts)" : std::string()) << ", " << closed << " closed, " << n_open << " open; realized "
      << std::fixed << std::setprecision(2) << book.acct["realized"].get<double>() << " over " << book.acct["trades"].get<int>()
      << " trades (" << book.acct["wins"].get<int>() << " won)";
  return out.str();
}

int main(int argc, char **argv) {
  std::string cmd = argc > 1 ? argv[1] : "status";
  int64_t now = (int64_t)time(nullptr);
  for(int i = 2; i + 1 < argc; i++) if(std::string(argv[i]) == "--now") now = std::stoll(argv[i + 1]);
  Env env = load_env();
  std::string var = env.get("OCAvar", env.var());
  std::string candles = var + "/oca_market/candles", futures = var + "/oca_market/futures";
  Settings s = load_settings(env.data + "/trading/winter_settings.json");
  Book book;
  book.dir = env.data + "/trading/coinbase/virtual_winter";
  book.load(s.start_cash);
  if(book.acct["created"].get<std::string>().empty()) book.acct["created"] = iso_et(now);
  if(cmd == "status") {
    std::cout << book.acct.dump(1) << "\n";
    return 0;
  }
  if(cmd != "cycle") { std::cerr << "usage: oca_winter cycle|status [--now UNIX]\n"; return 2; }
  if(!s.enabled) { std::cout << "winter: off (winter_settings.json enabled false)\n"; return 0; }
  std::cout << cycle(s, book, candles, futures, now, load_ai_plan(env.data, now)) << "\n";
  return 0;
}
