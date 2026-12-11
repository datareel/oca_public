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
// oca_shorts: the short side through Coinbase US futures (shorts.h; oca_public's python -m oca_trader.shorts twin).
//
//   oca_shorts scan|cycle|flatten|status [--data-dir DIR] [--plan CSV] [--replay DIR --now UNIX]
//
//   scan     the CIP analysis of every coin with a Coinbase futures contract -> screeners/cip/reports/cip_futures_candidates.csv
//   cycle    exits for filled shorts, the closed ones logged, new SELL_STOP entries from the SHORT WATCH plans
//   flatten  cancel every working order and buy back every short
// The virtual futures broker only (paper and live futures come with the owner's go, separately from spot).
// --replay DIR: bars/<P>.jsonl (5 minute CANDLE rows of the futures products) and futures.jsonl (FUTURE rows).
// ----------------------------------------------------------- //

#include <ctime>
#include <iostream>
#include <string>
#include <vector>

#include "../oca_common/oca_main_guard.h"
#include "bars.h"
#include "cip_run.h"
#include "entry_gates.h"
#include "oca_env.h"
#include "shorts.h"

using namespace oca;
using namespace oca::trader;

static Bars rows_to_bars(const std::vector<py::Row> &rows) {
  std::map<int64_t, const py::Row *> by;
  for(auto &r : rows) by[records::parse_utc(r.s("start"))] = &r;
  Bars b;
  for(auto &kv : by) {
    b.time.push_back(kv.first);
    b.open.push_back(kv.second->f("open")); b.high.push_back(kv.second->f("high")); b.low.push_back(kv.second->f("low"));
    b.close.push_back(kv.second->f("close")); b.volume.push_back(kv.second->f("volume"));
  }
  return b;
}

// str(dict) of a peak status, as Python prints the dict scan writes into the CSV
static std::string status_repr(const cip::PeakStatus &s) {
  auto q = [](const std::string &x) { return "'" + x + "'"; };
  std::string o = "{'state': " + q(s.state);
  if(s.state != "none") {
    o += ", 'window': {'start_how': " + std::to_string(s.window.start_how) + ", 'end_how': " + std::to_string(s.window.end_how) +
         ", 'hours': " + std::to_string(s.window.hours) + ", 'start': " + q(s.window.start) + ", 'end': " + q(s.window.end) +
         ", 'activity': " + Obj::number(s.window.activity).pystr() + ", 'ret_pct': " + Obj::number(s.window.ret_pct).pystr() +
         ", 'up_frac': " + Obj::number(s.window.up_frac).pystr() + "}";
    o += s.state == "in" ? ", 'hours_left': " + std::to_string(s.hours_left) : ", 'hours_until': " + std::to_string(s.hours_until);
  }
  return o + "}";
}

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: oca_shorts scan|cycle|flatten|status [options]\n"; return 2; }
  std::string cmd = argv[1], data_dir, plan, replay, settings_file;
  int64_t now = (int64_t)time(nullptr);
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--data-dir") data_dir = val();
    else if(a == "--plan") plan = val();
    else if(a == "--replay") replay = val();
    else if(a == "--now") now = std::stoll(val());
    else if(a == "--settings-file") settings_file = val();
    else if(a == "--mode") { if(val() != "virtual") { std::cerr << "oca_shorts: virtual only\n"; return 2; } }
    else { std::cerr << "oca_shorts: unknown argument " << a << "\n"; return 2; }
  }
  Env env = load_env();
  if(data_dir.empty()) data_dir = env.data;
  TradePaths tp{data_dir};
  auto clk = [now]() { return now; };
  try {
    // the regime overlay (trade_settings_<state>.json, 11/24) only on a real run
    std::string rstate = replay.empty() ? regime_state(env.get("OCAvar", env.var()) + "/oca_market/regime.json") : "";
    TradeSettings s = TradeSettings::load(settings_file.empty() ? tp.settings_file() : settings_file, rstate);
    std::vector<Obj> futures;
    providers::Coinbase cb;
    if(!replay.empty()) futures = [&]() { std::vector<Obj> v; for(auto &r : bars::read_lines(replay + "/futures.jsonl")) v.push_back(py::loads(r.dumps())); return v; }();
    else for(auto &r : futures_rows(cb)) futures.push_back(py::loads(r.dumps()));
    std::string reports = data_dir + "/screeners/cip/reports";
    if(cmd == "scan") {
      providers::MarketData md;
      cip::Settings cs;
      cip::LiveSource src(md, env.get("OCAvar", env.var()), cs.quotes, "auto", now);
      std::vector<py::Row> snapshot = cip::snapshot_frame(src.products());
      std::map<std::string, py::Row> snap;
      for(auto &r : snapshot) snap[r.s("product_id")] = r;
      std::set<std::string> roots;
      for(auto &f : futures) {
        const Obj *r = f.get("root"), *td = f.get("trading_disabled");
        if(r && r->truthy() && !(td && td->truthy())) { std::string x = r->text(); for(auto &c : x) c = (char)toupper((unsigned char)c); roots.insert(x); }
      }
      std::vector<py::Row> rows;
      size_t shorts = 0;
      for(auto &root : roots) {
        std::string pid = root + "-USD";
        if(!snap.count(pid)) continue;
        try {
          cip::Analyzed a = cip::analyze_coin(pid, src, cs, snap[pid], now);
          a.coin.r["Peak_Status"] = py::Value::str(status_repr(a.coin.status));
          if(a.coin.r.s("Action") == "SHORT WATCH") shorts++;
          rows.push_back(a.coin.r);
        } catch(const cip::DataError &) { continue; }
      }
      if(!rows.empty()) {
        std::vector<std::string> all = cip::columns_of(rows), cols;
        std::set<std::string> lead(cip::LEAD_COLUMNS().begin(), cip::LEAD_COLUMNS().end()), have(all.begin(), all.end());
        for(auto &c : cip::LEAD_COLUMNS()) if(have.count(c)) cols.push_back(c);
        for(auto &c : all) if(!lead.count(c)) cols.push_back(c);
        cip::atomic_write(reports + "/cip_futures_candidates.csv", cip::to_csv(rows, cols));
      }
      std::cout << rows.size() << " futures coins analyzed, " << shorts << " SHORT WATCH\n";
      return 0;
    }
    VirtualFuturesBroker broker(tp.root() + "/coinbase/virtual_futures/account.json", s, clk, futures);
    BarsLoader loader;
    std::unique_ptr<providers::MarketData> md;
    if(!replay.empty()) {
      loader = [replay, now](const std::string &p) {
        std::string f = replay + "/bars/" + p + ".jsonl";
        if(!fs::exists(f)) throw std::runtime_error(p + " candles: no data");
        std::vector<py::Row> rows;
        for(auto &r : bars::read_lines(f)) { int64_t t = records::parse_utc(r.s("start")); if(t >= now - 3 * 3600 && t < now) rows.push_back(r); }
        if(rows.empty()) throw std::runtime_error(p + " candles: no data");
        return rows_to_bars(rows);
      };
    } else {
      md.reset(new providers::MarketData());
      providers::MarketData *m = md.get();
      std::string var = env.get("OCAvar", env.var());
      loader = [m, var, now](const std::string &p) {
        bars::BarStore store(*m, var);
        store.now = [now]() { return now; };
        auto rows = store.candles(p, "FIVE_MINUTE", now - 3 * 3600, now);
        if(rows.empty()) throw std::runtime_error(p + " candles: no data");
        return rows_to_bars(rows);
      };
    }
    ShortTrader t(s, tp, broker, clk, loader);
    if(cmd == "status") {
      Obj o = Obj::new_dict();
      o.set("cash", broker.state["cash"]); o.set("free", Obj::number(broker.free()));
      Obj ps = Obj::new_dict();
      for(auto &p : broker.positions()) ps.set(p.first, *p.second);
      o.set("positions", ps);
      std::cout << o.dumps(1) << "\n";
      return 0;
    }
    if(cmd == "flatten") { std::cout << t.flatten() << "\n"; return 0; }
    if(cmd != "cycle") { std::cerr << "oca_shorts: unknown command " << cmd << "\n"; return 2; }
    std::vector<Obj> candidates;
    std::vector<std::string> paths = plan.empty() ? std::vector<std::string>{reports + "/cip_futures_candidates.csv", reports + "/cip_candidates.csv"}
                                                  : std::vector<std::string>{plan};
    for(auto &p : paths) if(fs::exists(p)) { auto v = read_csv_records(p); candidates.insert(candidates.end(), v.begin(), v.end()); }
    std::vector<Obj> uniq;
    std::set<std::string> seen;
    for(auto &r : candidates) { std::string k = r.get("Product") ? r.get("Product")->pystr() : "None"; if(seen.insert(k).second) uniq.push_back(r); }
    std::cout << t.cycle(uniq, futures) << "\n";
  } catch(const TradeConfigError &e) {
    std::cout << "ERROR: " << e.what() << "\n";
    return 2;
  } catch(const BrokerError &e) {
    std::cout << "BROKER ERROR: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
