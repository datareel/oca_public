// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/20/2026
// Date Last Modified: 11/20/2026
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
// cockpit_model.h: what the OCA cockpit shows, read from the data roots without a window (oca_cockpit --dump and
// the window use the same code). Read only: nothing here writes, places, cancels or changes anything.
//
//   accounts     every trading/coinbase/<mode>/ folder of production and of each dev core: the ledger of today
//                (<ET day>.jsonl), account.json, the trader page summary (screeners/cip/trader/cip_trader.json,
//                cip_trader_trades.csv, cip_trader_days.csv when its mode is the account's), trading/KILL
//   prices       the newest Coinbase products snapshot (var/oca_market/products/<UTC day>.jsonl, every 5 minutes)
//   health       proc/oca_process_check.json, each manager's var/<name>/heartbeat and state.json, the regime
//                (var/oca_market/regime.json), the settings problems (var/oca_settings_problems.json)
// Header only (no wx).
// ----------------------------------------------------------- //
#ifndef __OCAMON_COCKPIT_MODEL_H__
#define __OCAMON_COCKPIT_MODEL_H__

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "oca_clock.h"

namespace ocamon {
namespace cockpit {

namespace fs = std::filesystem;
using json = nlohmann::json;

inline std::string read_text(const std::string &p) {
  std::ifstream in(p);
  if(!in) return "";
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}
inline json read_json(const std::string &p) {
  std::string t = read_text(p);
  if(t.empty()) return json();
  try { return json::parse(t); } catch(...) { return json(); }
}
inline long long mtime_of(const std::string &p) {
  struct stat st;
  return stat(p.c_str(), &st) == 0 ? (long long)st.st_mtime : -1;
}
// Python's json writes NaN; nlohmann does not read it
inline json parse_line(std::string l) {
  for(size_t p; (p = l.find("NaN")) != std::string::npos;) l.replace(p, 3, "null");
  for(size_t p; (p = l.find("-Infinity")) != std::string::npos;) l.replace(p, 9, "null");
  for(size_t p; (p = l.find("Infinity")) != std::string::npos;) l.replace(p, 8, "null");
  return json::parse(l);
}
inline double num(const json &j, const char *k, double d = 0) {
  if(!j.is_object() || !j.contains(k) || !j[k].is_number()) return d;
  return j[k].get<double>();
}
inline std::string str(const json &j, const char *k) {
  if(!j.is_object() || !j.contains(k) || j[k].is_null()) return "";
  return j[k].is_string() ? j[k].get<std::string>() : j[k].dump();
}

// a CSV file as rows of name -> text (quoted fields with commas and "" handled)
inline std::vector<std::map<std::string, std::string>> read_csv(const std::string &p) {
  std::vector<std::map<std::string, std::string>> out;
  std::ifstream in(p);
  std::string line;
  std::vector<std::string> head;
  auto split = [](const std::string &l) {
    std::vector<std::string> f;
    std::string cur;
    bool q = false;
    for(size_t i = 0; i < l.size(); i++) {
      char c = l[i];
      if(q) {
        if(c == '"' && i + 1 < l.size() && l[i + 1] == '"') { cur += '"'; i++; }
        else if(c == '"') q = false;
        else cur += c;
      } else if(c == '"') q = true;
      else if(c == ',') { f.push_back(cur); cur.clear(); }
      else if(c != '\r') cur += c;
    }
    f.push_back(cur);
    return f;
  };
  while(std::getline(in, line)) {
    if(line.empty()) continue;
    auto f = split(line);
    if(head.empty()) { head = f; continue; }
    std::map<std::string, std::string> r;
    for(size_t i = 0; i < head.size() && i < f.size(); i++) r[head[i]] = f[i];
    out.push_back(r);
  }
  return out;
}
inline double fnum(const std::string &s) { try { return s.empty() ? 0 : std::stod(s); } catch(...) { return 0; } }

struct Position {
  std::string product;
  double qty = 0, price = NAN, avg_buy = NAN;   // price: the newest snapshot; avg_buy: the filled entry buys (estimate)
  double value() const { return std::isnan(price) ? NAN : qty * price; }
  double pnl() const { return std::isnan(price) || std::isnan(avg_buy) ? NAN : qty * (price - avg_buy); }
};

struct Order {
  std::string product, side, leg, purpose, type, status, client_id, placed_at, why_not;
  double size = 0, limit = NAN, stop = NAN, filled = 0;
};

struct Event {        // one ledger line of today, for the table
  std::string time, event, product, text;
};

struct Account {
  std::string root_name, root, mode, dir;     // dir: trading/coinbase/<mode>
  bool production = false;
  bool live() const { return mode == "live"; }
  bool preview() const { return mode == "live_preview"; }
  std::string label() const {
    std::string m = mode == "live" ? "LIVE" : mode == "live_preview" ? "live preview" : mode == "virtual_futures" ? "virtual futures (shorts)" : mode;
    return (production ? std::string("production ") : "dev core " + root_name + " ") + m;
  }
  // from the files
  bool has_account = false, has_summary = false;
  double cash = NAN, start_cash = NAN;
  std::vector<Position> positions;
  std::vector<Order> working;
  std::vector<Event> events;                   // today, oldest first
  std::map<std::string, int> refusals;         // reason -> count today
  std::map<std::string, std::set<std::string>> refused_products;
  int placed = 0, fills = 0, cancels = 0, previews = 0, errors = 0, cycles = 0;
  std::string last_cycle, kill;                // kill: trading/KILL text ("" = clear)
  long long ledger_age = -1;                   // seconds since today's ledger changed
  long long cycle_age = -1;                    // seconds since the trader's last good cycle (proc/trader_cycle[_<mode>].last)
  json goal;                                   // the newest goal event
  json summary;                                // cip_trader.json
  std::vector<std::map<std::string, std::string>> trades, days;
  double today_net = NAN, to_date_net = NAN;
  int today_trades = 0, today_wins = 0, wins = 0, losses = 0;
  double open_value() const { double v = 0; for(auto &p : positions) if(!std::isnan(p.value())) v += p.value(); return v; }
  double open_pnl() const { double v = 0; for(auto &p : positions) if(!std::isnan(p.pnl())) v += p.pnl(); return v; }
};

struct Manager {
  std::string name, state, last_job, why;
  long long heartbeat_age = -1;
  int last_rc = 0;
  bool paused = false, stopped = false;
};

struct Snapshot {
  long long now = 0;
  std::string et_day, et_clock, prices_time;
  std::vector<Account> accounts;
  std::map<std::string, double> prices;
  json check, regime, settings_problems;
  std::vector<Manager> managers;
  long long check_age = -1, cip_age = -1, prices_age = -1;
};

// the newest price of each product: the last lines of today's (else yesterday's) products snapshot file
inline void load_prices(const std::string &main_root, long long now, Snapshot &s) {
  for(int back = 0; back < 2 && s.prices.empty(); back++) {
    time_t t = (time_t)(now - back * 86400);
    struct tm u;
    gmtime_r(&t, &u);
    char day[16];
    strftime(day, sizeof(day), "%Y-%m-%d", &u);
    std::string p = main_root + "/var/oca_market/products/" + day + ".jsonl";
    std::ifstream in(p, std::ios::binary | std::ios::ate);
    if(!in) continue;
    long long size = in.tellg(), take = std::min(size, 4LL * 1024 * 1024);
    in.seekg(size - take);
    std::string buf(take, '\0');
    in.read(&buf[0], take);
    std::vector<std::string> lines;
    std::stringstream ss(buf);
    std::string l;
    std::getline(ss, l);                       // the first piece may be cut
    while(std::getline(ss, l)) if(!l.empty()) lines.push_back(l);
    std::string newest;
    for(auto it = lines.rbegin(); it != lines.rend(); ++it) {
      json j;
      try { j = parse_line(*it); } catch(...) { continue; }
      std::string ts = str(j, "timestamp_utc");
      if(newest.empty()) newest = ts;
      if(ts != newest && s.prices.size() > 50) break;     // the whole newest snapshot (and a little before)
      std::string pid = str(j, "product_id");
      if(!pid.empty() && j.contains("price") && j["price"].is_number() && !s.prices.count(pid)) s.prices[pid] = j["price"].get<double>();
    }
    s.prices_time = newest;
    s.prices_age = mtime_of(p) < 0 ? -1 : now - mtime_of(p);
  }
}

inline void load_account(Account &a, const Snapshot &s) {
  json acct = read_json(a.dir + "/account.json");
  if(acct.is_object()) {
    a.has_account = true;
    a.cash = num(acct, "cash", NAN);
    a.start_cash = num(acct, "start_cash", NAN);
    std::map<std::string, double> cost, qty_b;
    if(acct.contains("orders") && acct["orders"].is_object())
      for(auto &kv : acct["orders"].items()) {
        const json &o = kv.value();
        Order r;
        r.client_id = kv.key(); r.product = str(o, "product"); r.side = str(o, "side"); r.leg = str(o, "leg");
        r.purpose = str(o, "purpose"); r.type = str(o, "order_type"); r.status = str(o, "status");
        r.placed_at = str(o, "placed_at"); r.why_not = str(o, "why_not");
        r.size = num(o, "base_size"); r.limit = num(o, "limit_price", NAN); r.stop = num(o, "stop_price", NAN); r.filled = num(o, "filled_qty");
        if(r.status == "OPEN" || r.status == "PENDING" || r.status == "QUEUED") a.working.push_back(r);
        if(r.side == "BUY" && r.filled > 0 && o.contains("filled_price") && o["filled_price"].is_number()) {
          cost[r.product] += r.filled * o["filled_price"].get<double>();
          qty_b[r.product] += r.filled;
        }
      }
    if(acct.contains("positions") && acct["positions"].is_object())
      for(auto &kv : acct["positions"].items()) {
        double q = kv.value().is_number() ? kv.value().get<double>() : num(kv.value(), "qty");
        if(q <= 0) continue;
        Position p;
        p.product = kv.key(); p.qty = q;
        auto pr = s.prices.find(p.product);
        if(pr != s.prices.end()) p.price = pr->second;
        if(qty_b[p.product] > 0) p.avg_buy = cost[p.product] / qty_b[p.product];
        a.positions.push_back(p);
      }
    std::sort(a.positions.begin(), a.positions.end(), [](const Position &x, const Position &y) { return x.product < y.product; });
  }
  std::string ledger = a.dir + "/" + s.et_day + ".jsonl";
  long long mt = mtime_of(ledger);
  a.ledger_age = mt < 0 ? -1 : s.now - mt;
  for(const std::string &stamp : {a.mode == "virtual" ? std::string("trader_cycle") : "trader_cycle_" + a.mode,
                                  a.mode == "virtual_futures" ? std::string("shorts_cycle") : std::string()}) {
    if(stamp.empty()) continue;
    long long st = mtime_of(a.root + "/proc/" + stamp + ".last");
    if(st >= 0 && (a.cycle_age < 0 || s.now - st < a.cycle_age)) a.cycle_age = s.now - st;
  }
  std::ifstream in(ledger);
  std::string line;
  while(std::getline(in, line)) {
    json e;
    try { e = parse_line(line); } catch(...) { continue; }
    std::string ev = str(e, "event"), t = str(e, "time");
    if(ev == "cycle_ok") { a.cycles++; a.last_cycle = t; continue; }
    if(ev == "goal") { a.goal = e; continue; }
    Event r;
    r.time = t.size() >= 19 ? t.substr(11, 8) : t; r.event = ev; r.product = str(e, "product");
    if(ev == "refused") {
      std::string why = str(e, "reason");
      a.refusals[why]++;
      a.refused_products[why].insert(r.product);
      r.text = why;
    } else if(ev == "placed" || ev == "previewed") {
      const json &in2 = e.contains("intent") ? e["intent"] : e;
      r.product = str(in2, "product");
      char b[200];
      snprintf(b, sizeof(b), "%s %s %s %g @ %s%s", str(in2, "side").c_str(), str(in2, "order_type").c_str(), str(in2, "leg").c_str(),
               num(in2, "base_size"), str(in2, "limit_price").c_str(), str(in2, "purpose").empty() ? "" : (" (" + str(in2, "purpose") + ")").c_str());
      r.text = b;
      if(ev == "placed") a.placed++; else a.previews++;
    } else if(ev == "status") {
      std::string st = str(e, "status");
      r.text = st + (num(e, "filled_qty") > 0 ? " filled " + str(e, "filled_qty") + " @ " + str(e, "filled_price") : "");
      if(st == "FILLED") a.fills++;
      if(st == "OPEN") continue;            // a resting order's poll: not news
    } else if(ev == "cancel_requested") { a.cancels++; r.text = str(e, "client_order_id") + " " + str(e, "reason"); }
    else if(ev == "error" || ev == "broker_error" || ev == "rejected") { a.errors++; r.text = e.dump().substr(0, 240); }
    else {
      json rest = e;
      rest.erase("time"); rest.erase("event"); rest.erase("product");
      r.text = rest.dump().substr(0, 240);
    }
    a.events.push_back(r);
  }
  std::string kill = read_text(a.root + "/trading/KILL");
  while(!kill.empty() && isspace((unsigned char)kill.back())) kill.pop_back();
  a.kill = kill;
  // the trader page's summary for this mode (the virtual trader writes it)
  json sum = read_json(a.root + "/screeners/cip/trader/cip_trader.json");
  if(sum.is_object() && str(sum, "mode") == a.mode) {
    a.has_summary = true;
    a.summary = sum;
    a.trades = read_csv(a.root + "/screeners/cip/trader/cip_trader_trades.csv");
    a.days = read_csv(a.root + "/screeners/cip/trader/cip_trader_days.csv");
    a.to_date_net = num(sum, "net", NAN);
    a.today_net = 0;
    for(auto &d : a.days)
      if(d["Day"] == s.et_day) { a.today_net = fnum(d["Net"]); a.today_trades = (int)fnum(d["Trades"]); a.today_wins = (int)fnum(d["Wins"]); }
    for(auto &t : a.trades) { if(t["Result"] == "Win") a.wins++; else if(t["Result"] == "Loss") a.losses++; }
  }
}

inline void load_managers(const std::string &root, const std::string &prefix, Snapshot &s) {
  std::error_code ec;
  std::vector<std::string> dirs;
  // var/<x>_manager/heartbeat, .../<model>/heartbeat (hold), .../<api>/<mode>/heartbeat (trader): three levels at most
  std::function<void(const fs::path &, int)> walk = [&](const fs::path &d, int depth) {
    if(fs::exists(d / "heartbeat")) dirs.push_back(d.string());
    if(depth >= 2) return;
    std::error_code e2;
    for(auto &e : fs::directory_iterator(d, e2))
      if(e.is_directory() && e.path().filename() != "control") walk(e.path(), depth + 1);
  };
  for(auto &e : fs::directory_iterator(root + "/var", ec))
    if(e.is_directory() && e.path().filename().string().find("_manager") != std::string::npos) walk(e.path(), 0);
  std::sort(dirs.begin(), dirs.end());
  for(auto &d : dirs) {
    Manager m;
    m.name = prefix + d.substr(root.size() + 5);
    long long hb = mtime_of(d + "/heartbeat");
    m.heartbeat_age = hb < 0 ? -1 : s.now - hb;
    json st = read_json(d + "/state.json");
    m.paused = st.is_object() && st.value("paused", false);
    m.why = str(st, "reason");
    if(st.is_object() && st.contains("last_run") && st["last_run"].is_object()) {
      m.last_job = str(st["last_run"], "job");
      m.last_rc = (int)num(st["last_run"], "rc");
    }
    m.stopped = fs::exists(d + "/stopped");
    m.state = m.stopped ? "stopped" : m.paused ? "paused" : m.heartbeat_age < 0 ? "never ran" : m.heartbeat_age > 600 ? "NOT RUNNING" : m.heartbeat_age > 180 ? "slow" : "running";
    s.managers.push_back(m);
  }
}

struct Root { std::string name, root; bool production = false; };

inline Snapshot load(const std::vector<Root> &roots, long long now = 0) {
  Snapshot s;
  s.now = now ? now : (long long)time(nullptr);
  oca::clock::Local et = oca::clock::to_et(s.now);
  s.et_day = et.date();
  char clk[32];
  snprintf(clk, sizeof(clk), "%02d:%02d:%02d ET", et.hour, et.minute, et.second);
  s.et_clock = clk;
  std::string main_root = roots.empty() ? "" : roots[0].root;
  load_prices(main_root, s.now, s);
  for(auto &r : roots) {
    std::error_code ec;
    std::vector<std::string> modes;
    for(auto &e : fs::directory_iterator(r.root + "/trading/coinbase", ec)) if(e.is_directory()) modes.push_back(e.path().filename().string());
    auto rank = [](const std::string &m) { return m == "live" ? 0 : m == "live_preview" ? 1 : m == "paper" ? 2 : m == "virtual" ? 3 : 4; };
    std::sort(modes.begin(), modes.end(), [&](const std::string &x, const std::string &y) { return rank(x) != rank(y) ? rank(x) < rank(y) : x < y; });
    for(auto &m : modes) {
      Account a;
      a.root_name = r.name; a.root = r.root; a.mode = m; a.production = r.production; a.dir = r.root + "/trading/coinbase/" + m;
      load_account(a, s);
      s.accounts.push_back(a);
    }
    load_managers(r.root, r.production ? "" : r.name + ": ", s);
  }
  s.check = read_json(main_root + "/proc/oca_process_check.json");
  long long c = mtime_of(main_root + "/proc/oca_process_check.json");
  s.check_age = c < 0 ? -1 : s.now - c;
  long long cip = mtime_of(main_root + "/screeners/cip/reports/cip_daytrade_top10.csv");
  s.cip_age = cip < 0 ? -1 : s.now - cip;
  s.regime = read_json(main_root + "/var/oca_market/regime.json");
  s.settings_problems = read_json(main_root + "/var/oca_settings_problems.json");
  return s;
}

inline std::string age_text(long long sec) {
  if(sec < 0) return "never";
  char b[32];
  if(sec < 120) snprintf(b, sizeof(b), "%llds ago", sec);
  else if(sec < 7200) snprintf(b, sizeof(b), "%lldm ago", sec / 60);
  else if(sec < 172800) snprintf(b, sizeof(b), "%lldh ago", sec / 3600);
  else snprintf(b, sizeof(b), "%lldd ago", sec / 86400);
  return b;
}

// "Are we making money?": the one line verdict on top
inline std::string verdict(const Snapshot &s) {
  const Account *live = nullptr;
  for(auto &a : s.accounts) if(a.production && a.live()) live = &a;
  if(!live || (!live->fills && !live->has_summary)) return "LIVE: NOT TRADING LIVE YET (live preview checks orders, places none)";
  char b[200];
  snprintf(b, sizeof(b), "LIVE: today %+.2f, to date %+.2f", std::isnan(live->today_net) ? 0.0 : live->today_net,
           std::isnan(live->to_date_net) ? 0.0 : live->to_date_net);
  return b;
}

}  // namespace cockpit
}  // namespace ocamon

#endif  // __OCAMON_COCKPIT_MODEL_H__
