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
// oca_trader: the OCA CIP trader in C++ (oca_public's python/oca_trader twin, the same ledgers and account file).
//
//   oca_trader check|cycle|flatten|status|goal|kill|unkill|reset-virtual|report --mode off|virtual|paper|live_preview|live
//   oca_trader preview-order --mode live_preview --product P --size N --limit PRICE   (one order through Coinbase's preview)
//   OCA_COINBASE_TEST_ORDER=1 oca_trader test-order --mode live --product P --size N --limit PRICE   (one real order far
//              under the market, cancelled at once; at most $20, limit at most half the price)
//              [--data-dir DIR] [--plan-file CSV] [--settings-file JSON] [--reason TEXT] [--flatten] [--cash N]
//              [--core NAME] [--replay DIR --now UNIX]
//
// Modes: virtual (the realistic fill model on Coinbase 5 minute bars), paper (the same fill model fed with the live
// Coinbase book every cycle, its own account in trading/coinbase/paper), live (check and status are a read-only look
// at the Coinbase account, coinbase_live.h; real orders only with the live switch at live, OCA_COINBASE_LIVE=1 and
// a production core with no AI agent). paper and live run only for the production core (OCA_CORE empty).
//   oca_trader live-switch [status|off|preview|live] [--confirm "PREVIEW coinbase"|"LIVE coinbase"] [--reason TEXT]
//   oca_trader halt [--reason TEXT]   the live switch off + the live kill switch tripped, no confirm
// --replay DIR: a recorded market (bars/<P>.jsonl FIVE_MINUTE CANDLE rows, products.jsonl) at --now, no network.
// Exit 0 = done, 1 = broker error, 2 = a setting or mode problem.
// ----------------------------------------------------------- //

#include <sys/file.h>

#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>
#include <memory>
#include <string>
#include <vector>

#include "../oca_common/oca_main_guard.h"
#include "coinbase_broker.h"
#include "coinbase_live.h"
#include "bars.h"
#include "oca_env.h"
#include "providers.h"
#include "registry.h"
#include "cip_public.h"
#include "trader_page.h"
#include "hold_trader.h"
#include "trader.h"
#include "bars_fallback.h"

using namespace oca;
using namespace oca::trader;

static Bars to_bars(const std::vector<py::Row> &rows) {
  std::map<int64_t, const py::Row *> by;
  for(auto &r : rows) by[records::parse_utc(r.s("start"))] = &r;     // to_ohlcv: duplicates keep the last, sorted
  Bars b;
  for(auto &kv : by) {
    b.time.push_back(kv.first);
    b.open.push_back(kv.second->f("open")); b.high.push_back(kv.second->f("high")); b.low.push_back(kv.second->f("low"));
    b.close.push_back(kv.second->f("close")); b.volume.push_back(kv.second->f("volume"));
  }
  return b;
}

// a real run's bars loader: bars_net_budget_sec of downloads a cycle, then (and after a failed download, which is not
// tried again this cycle) market_follow's cache (bars_fallback.h; the 12/23 simulator night)
static BarsLoader with_fallback(BarsLoader fetch, const std::string &var, const TradeSettings &settings, int64_t now) {
  auto cb = std::make_shared<fallback::CycleBars<Bars>>();
  cb->fetch = std::move(fetch);
  cb->to_frame = [](const std::vector<py::Row> &rows) { return to_bars(rows); };
  cb->market_dir = var + "/oca_market";
  cb->budget_sec = settings.bars_net_budget_sec;
  cb->now = now;
  cb->log = [](const std::string &m) { std::cerr << "oca_trader: " << m << "\n"; };
  return [cb](const std::string &p) { return (*cb)(p); };
}

static std::string cip_stamp(int64_t t) {
  oca::clock::Local l = oca::clock::to_et(t);
  char b[32];
  snprintf(b, sizeof(b), "%04d%02u%02u_%02d%02d%02d", l.year, l.month, l.day, l.hour, l.minute, l.second);
  return b;
}

static std::vector<Obj> product_rows(const std::vector<py::Row> &rows) {
  std::vector<Obj> out;
  for(auto &r : rows) out.push_back(py::loads(r.dumps()));
  return out;
}

static std::string read_file(const std::string &p) {
  std::ifstream in(p);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

int main(int argc, char **argv) {
  std::string po_product;
  double po_size = 0, po_limit = 0;      // preview-order (live_preview): one LIMIT BUY sent to Coinbase's order preview
  if(argc < 2) { std::cerr << "usage: oca_trader COMMAND --mode MODE [options]\n"; return 2; }
  std::string cmd = argv[1], mode = "off", data_dir, plan_file, settings_file, reason = "manual", replay, core, hold_model;
  std::string sw_level, confirm;         // live-switch LEVEL --confirm TEXT
  bool flat = false;
  double cash = 0;
  int64_t now_arg = 0;
  int first = 2;
  if(cmd == "live-switch" && argc > 2 && std::string(argv[2]).rfind("--", 0) != 0) { sw_level = argv[2]; first = 3; }
  for(int i = first; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--mode") mode = val();
    else if(a == "--data-dir") data_dir = val();
    else if(a == "--plan-file") plan_file = val();
    else if(a == "--settings-file") settings_file = val();
    else if(a == "--reason") reason = val();
    else if(a == "--flatten") flat = true;
    else if(a == "--cash") cash = std::stod(val());
    else if(a == "--product") po_product = val();
    else if(a == "--size") po_size = std::stod(val());
    else if(a == "--limit") po_limit = std::stod(val());
    else if(a == "--replay") replay = val();
    else if(a == "--now") now_arg = std::stoll(val());
    else if(a == "--core") core = val();
    else if(a == "--log-level") val();
    else if(a == "--model") hold_model = val();
    else if(a == "--confirm") confirm = val();
    else { std::cerr << "oca_trader: unknown argument " << a << "\n"; return 2; }
  }
  // settings-check --settings-file F (11/27, oca_cores/agent.h self_tune): the file loads as trade settings, else why not
  if(cmd == "settings-check") {
    try { TradeSettings::load(settings_file); std::cout << "ok\n"; return 0; }
    catch(const std::exception &e) { std::cout << e.what() << "\n"; return 1; }
  }
  static const std::set<std::string> cmds = {"check", "cycle", "flatten", "status", "goal", "kill", "unkill", "reset-virtual", "report", "preview-order", "alerts", "test-order", "manual", "manual-status", "hold", "live-switch", "halt"};
  if(!cmds.count(cmd)) { std::cerr << "oca_trader: unknown command " << cmd << "\n"; return 2; }
  if(cmd == "hold") {                   // the TAM / FAM hold trader (hold_trader.h): its own virtual account per model
    if(hold_model != "tam" && hold_model != "fam") { std::cerr << "oca_trader: hold needs --model tam|fam\n"; return 2; }
    mode = "virtual";
  }
  Env env = load_env();
  if(data_dir.empty()) data_dir = env.data;
  if(core.empty()) core = env.core;
  TradePaths tp{data_dir};
  int64_t now = now_arg ? now_arg : (int64_t)time(nullptr);
  auto clk = [now]() { return now; };
  KillSwitch kill{tp.kill_file(), tp.live_kill_file(mode)};
  // the live switch (trade_settings.h): status, off (never a confirm), preview / live (the typed confirm)
  if(cmd == "live-switch") {
    try {
      int have = live_switch_level(tp);
      if(sw_level.empty() || sw_level == "status") {
        std::cout << "live switch: " << live_switch_name(have) << " (" << tp.live_switch_file() << ")\n";
        return 0;
      }
      int want = sw_level == "live" ? 2 : sw_level == "preview" ? 1 : sw_level == "off" ? 0 : -1;
      if(want < 0) throw TradeConfigError("live-switch takes status, off, preview or live");
      if(want > 0) {
        std::string need = want == 2 ? LIVE_CONFIRM : PREVIEW_CONFIRM;
        if(confirm != need)
          throw TradeConfigError("live-switch " + sw_level + " needs --confirm \"" + need + "\"" +
                                 (want == 2 ? " (REAL MONEY: real orders on your Coinbase account; losses are real and a fill "
                                              "cannot be undone)" : " (the trade key is used for reads and order previews)"));
      }
      live_switch_set(tp, want, reason, now);
      std::cout << "live switch: " << live_switch_name(have) << " -> " << live_switch_name(want) << "\n";
      return 0;
    } catch(const std::exception &e) { std::cerr << "oca_trader: " << e.what() << "\n"; return 2; }
  }
  // halt: every live switch off and the live kill switch tripped, at once, no confirm (automate/kill_all_oca.sh too)
  if(cmd == "halt") {
    try {
      live_switch_set(tp, 0, "halt: " + reason, now);
      if(!std::filesystem::exists(tp.root() + "/KILL_live")) {
        std::ofstream(tp.root() + "/KILL_live") << nlohmann::json({{"reason", "halt: " + reason}, {"time", now}}).dump() << "\n";
      }
      std::cout << "HALT: live switch off, live kill switch tripped (" << reason << ")\n";
      return 0;
    } catch(const std::exception &e) { std::cerr << "oca_trader: " << e.what() << "\n"; return 2; }
  }
  if(cmd == "unkill") { std::string r = kill.clear(); std::cout << "kill switch cleared (was: " << (r.empty() ? "not tripped" : r) << ")\n"; return 0; }
  if(cmd == "kill" && mode == "off") {
    kill.trip(reason, now);
    std::cout << "kill switch tripped: " << reason << " (no orders cancelled: give --mode to cancel them)\n";
    return 0;
  }
  if(mode == "off") { std::cout << "mode is off: nothing to do (use --mode virtual)\n"; return 0; }
  if(cmd == "test-order") {
    // ONE small real order on the live account, placed far under the market so it cannot fill, read back and cancelled
    // at once: proves the trade key, the order path and the cancel before the first live day. Needs --mode live,
    // --product, --size, --limit, OCA_COINBASE_TEST_ORDER=1 (the owner's OK) and the live switch at live; only ever a
    // BUY with limit at most half the last price and size x limit at most $20.
    try {
      const char *ok = getenv("OCA_COINBASE_TEST_ORDER");
      if(mode != "live") throw TradeConfigError("test-order is --mode live only");
      check_live_switch(tp, 2, "test-order");
      if(!ok || std::string(ok) != "1") throw TradeConfigError("test-order needs OCA_COINBASE_TEST_ORDER=1 (the owner's OK)");
      oca::cores::Core c = oca::cores::resolve(core);
      if(!c.production()) throw TradeConfigError("test-order runs only on the production core");
      if(po_product.empty() || po_size <= 0 || po_limit <= 0) throw TradeConfigError("test-order needs --product P --size N --limit PRICE");
      if(po_size * po_limit > 20.0) throw TradeConfigError("test-order: size x limit is over $20");
      // the kill switch and OCA_TRADING_DISABLED hold the test order too (review 11/21 S8)
      if(kill.tripped()) throw TradeConfigError("test-order refused: the kill switch is tripped (" + kill.reason() + ")");
      TradeSettings settings = TradeSettings::load(settings_file.empty() ? tp.settings_file() : settings_file).for_mode("live");
      tp.create("live");
      CoinbaseBroker b(oca::cdp::load_trade_key(), settings, tp.mode_dir("live"), []() { return std::map<std::string, double>(); });
      providers::MarketData md;
      auto snap = md.products("USD", {"coinbase"});
      double last = 0;
      for(auto &r : snap) if(r.s("product_id") == po_product) last = r.f("price");
      if(!(last > 0)) throw TradeConfigError("test-order: no Coinbase price for " + po_product);
      if(po_limit > last * 0.5) throw TradeConfigError("test-order: the limit must be at most half the last price " + py::g(last, 8) + " (so it cannot fill)");
      OrderIntent oi;
      oi.product = po_product; oi.leg = "tt"; oi.side = "BUY"; oi.order_type = "LIMIT"; oi.base_size = po_size; oi.limit_price = po_limit;
      oi.client_order_id = "ocatest" + std::to_string(now); oi.purpose = "test";
      oi = b.normalize(oi);
      Obj r = b.place(oi.record());
      std::string placed_oid = r.get("order_id") ? r.get("order_id")->text() : "";
      try {
      std::cout << "placed " << oi.client_order_id << " BUY " << py::g(oi.base_size, 8) << " " << b.coinbase_id(po_product) << " at " << py::g(*oi.limit_price, 10)
                << " (Coinbase order " << r.get("order_id")->text() << ")\n";
      Obj d;
      if(b.order(oi.client_order_id, d)) std::cout << "read back: " << d.get("status")->text() << ", filled " << d.get("filled_qty")->pystr() << "\n";
      b.cancel(oi.client_order_id);
      if(b.order(oi.client_order_id, d)) std::cout << "after cancel: " << d.get("status")->text() << "\n";
      std::cout << "test order done: the trade key, placing, reading and cancelling work\n";
      return 0;
      } catch(const std::exception &e) {      // placed but not read back / cancelled: say which order is still open
        std::cout << "ERROR after the place: " << e.what() << "\nThe test order " << oi.client_order_id << " (Coinbase order "
                  << (placed_oid.empty() ? "?" : placed_oid) << ") may still be OPEN: cancel it in Coinbase.\n";
        return 2;
      }
    } catch(const std::exception &e) { std::cout << "ERROR: " << e.what() << "\n"; return 2; }
  }
  if(cmd == "alerts") {
    // the lines worth a phone alert since the last call (automate/oca_run.sh pipes them to oca_alert_push.sh after a
    // live unit's cycle): fills, kill switch trips, broker errors and rejects, flattens. Read-only on the ledger; the
    // offset of the last line read is kept in the mode folder's alerts.offset.
    std::string mdir = tp.mode_dir(mode), day = oca::clock::day_string(oca::clock::oca_day(now));
    std::string led = mdir + "/" + day + ".jsonl", off_file = mdir + "/alerts.offset";
    long long seen = 0;
    std::string seen_day;
    { std::ifstream in(off_file); in >> seen_day >> seen; }
    if(seen_day != day) seen = 0;
    std::ifstream in(led);
    std::string line;
    long long n = 0;
    while(std::getline(in, line)) {
      if(++n <= seen) continue;
      Obj r;
      try { r = py::loads(line); } catch(...) { continue; }
      std::string ev = r.get("event") ? r.get("event")->pystr() : "";
      auto g = [&](const char *k) { const Obj *v = r.get(k); return v ? v->pystr() : std::string("None"); };
      if(ev == "status" && g("status") == "FILLED")
        std::cout << "OCA " << mode << " FILL " << g("product") << " " << g("filled_qty") << " at " << g("filled_price") << " (" << g("client_order_id") << ")\n";
      else if(ev == "kill") std::cout << "OCA " << mode << " KILL SWITCH: " << g("reason") << "\n";
      else if(ev == "error") std::cout << "OCA " << mode << " BROKER ERROR: " << g("error") << "\n";
      else if(ev == "rejected") std::cout << "OCA " << mode << " REJECTED " << g("product") << ": " << g("code") << "\n";
      else if(ev == "flattened") std::cout << "OCA " << mode << " FLATTENED\n";
    }
    std::filesystem::create_directories(mdir);
    std::ofstream(off_file) << day << " " << n << "\n";
    return 0;
  }
  if(mode == "live" && (cmd == "check" || cmd == "status")) {
    // the read-only live check (coinbase_live.h): GET requests only, production core only, the live switch at preview
    try {
      check_live_switch(tp, 1, "live check");
      oca::cores::Core c = oca::cores::resolve(core);
      if(!c.production()) throw TradeConfigError("live check refused: core '" + c.name + "' is not the production core");
      TradeSettings settings = TradeSettings::load(settings_file.empty() ? tp.settings_file() : settings_file);
      CoinbaseLiveReader r(oca::cdp::load_trade_key(), settings.live_quote);
      r.open(false);
      auto st = live_status(r);
      if(cmd == "check") std::cout << live_check_line(st) << "\n";
      else std::cout << st.dump(1) << "\n";
      return 0;
    } catch(const oca::cores::CoreError &e) { std::cerr << "oca_trader: live check refused: " << e.what() << "\n"; return 2; }
    catch(const std::exception &e) { std::cerr << "oca_trader: " << e.what() << "\n"; return 2; }
  }
  try {
    if(!(cmd == "kill" || cmd == "status" || cmd == "goal" || cmd == "report" || cmd == "manual-status") || mode != "virtual") {
      // the core registry names the production core ($OCA_DATA/cores/registry.json; none = 'public'): the gate gets
      // "" for it and the core's name for any other, so paper and live run only on the production core
      std::string gate = core;
      if(mode == "paper" || mode == "live" || mode == "live_preview") {
        try {
          oca::cores::Core c = oca::cores::resolve(core);
          gate = c.production() ? "" : c.name;
        } catch(const oca::cores::CoreError &e) { throw TradeConfigError(mode + " mode refused: " + e.what()); }
      }
      check_mode(mode, gate, &tp);
    }
    // the regime overlay (trade_settings_<state>.json) only on a real run: replays and tests never read the regime
    std::string rstate = replay.empty() && mode != "live" && mode != "live_preview" ? regime_state(env.get("OCAvar", env.var()) + "/oca_market/regime.json") : "";
    TradeSettings settings = TradeSettings::load(settings_file.empty() ? tp.settings_file() : settings_file, rstate).for_mode(mode);
    if(cmd == "hold") { mode = "virtual_" + hold_model; settings.virtual_cash = settings.hold_virtual_cash; }
    tp.create(mode);
    int lock = open(tp.lock_file(mode).c_str(), O_RDWR | O_CREAT, 0644);
    if(lock < 0 || flock(lock, LOCK_EX | LOCK_NB) != 0) { std::cout << "another trader run holds the lock: exiting\n"; return 0; }
    if(mode == "live" || mode == "live_preview") {
      // the real Coinbase account (coinbase_broker.h), only past check_mode. live: real orders (the live switch at live,
      // OCA_COINBASE_LIVE=1, the production core; an AI core too since 12/10). live_preview (the switch at preview): every order goes
      // to Coinbase's order preview, nothing is placed. Both use the live limits (live_settings) and never sell coins the
      // trader did not buy.
      if(!(cmd == "cycle" || cmd == "flatten" || cmd == "kill" || cmd == "goal" || cmd == "status" || cmd == "manual" || cmd == "manual-status" ||
           (cmd == "preview-order" && mode == "live_preview")))
        throw TradeConfigError(cmd + " is not a " + mode + " command (cycle, flatten, kill, goal, status, manual, manual-status; preview-order in live_preview)");
      Trader *tp_trader = nullptr;
      OwnCoins own = [&tp_trader]() {
        std::map<std::string, double> out;
        if(!tp_trader) return out;
        DayState st = tp_trader->ledger.state();
        for(auto &h : st.held()) out[h.first] = h.second->qty();
        DayState ms = tp_trader->manual.ledger.state();      // and what manual tickets bought (manual.h)
        for(auto &h : ms.held()) out[h.first] += h.second->qty();
        return out;
      };
      CoinbaseBroker live_broker(oca::cdp::load_trade_key(), settings, tp.mode_dir(mode), own, mode == "live_preview");
      std::unique_ptr<providers::MarketData> lmd(new providers::MarketData());
      std::string var = env.get("OCAvar", env.var());
      providers::MarketData *m = lmd.get();
      BarsLoader lloader = with_fallback([m, var, now](const std::string &p) {
        bars::BarStore store(*m, var);
        store.now = [now]() { return now; };
        auto rows = store.candles(p, "FIVE_MINUTE", now - 3 * 3600, now);
        if(rows.empty()) throw std::runtime_error(p + " candles: no data");
        return to_bars(rows);
      }, var, settings, now);
      Trader lt(mode, settings, tp, &live_broker, plan_file.empty() ? tp.plan_file() : plan_file,
                (cmd == "cycle" || cmd == "flatten" || cmd == "kill" || cmd == "manual") ? lloader : BarsLoader(), clk, [](int) {});
      tp_trader = &lt;
      lt.sleep_fn = [](int s) { sleep(s); };
      lt.regime_file = var + "/oca_market/regime.json";      // live keeps regime_gate's default (record)
      lt.news_file = var + "/oca_news/breaking.json";         // and news_gate's
      if(cmd == "preview-order") {
        // one LIMIT BUY through Coinbase's order preview (nothing is placed): checks the key, the product, the
        // increments and the funds before the first real order
        if(po_product.empty() || po_size <= 0 || po_limit <= 0) throw TradeConfigError("preview-order needs --product P --size N --limit PRICE");
        OrderIntent oi;
        oi.product = po_product; oi.leg = "b1"; oi.side = "BUY"; oi.order_type = "LIMIT"; oi.base_size = po_size; oi.limit_price = po_limit;
        oi.client_order_id = "ocapreview" + std::to_string(now); oi.purpose = "entry";
        oi = live_broker.normalize(oi);
        Obj r = live_broker.place(oi.record());
        std::cout << "preview of BUY " << py::g(oi.base_size, 8) << " " << live_broker.coinbase_id(po_product) << " at " << py::g(*oi.limit_price, 10)
                  << ": accepted by Coinbase's preview (" << r.get("order_id")->text() << "); nothing was placed\n";
        return 0;
      }
      if(cmd == "cycle") std::cout << lt.cycle() << "\n";
      else if(cmd == "manual") std::cout << lt.work_manual() << "\n";
      else if(cmd == "manual-status") { lt.manual.write_status({}); std::cout << read_file(lt.manual.dir + "/status.json"); }
      else if(cmd == "flatten") std::cout << lt.flatten() << "\n";
      else if(cmd == "kill") std::cout << lt.trip(reason, flat) << "\n";
      else if(cmd == "goal") {
        DayState st = lt.ledger.state();
        GoalPlan gp;
        std::cout << (lt.goal_plan(st, {}, gp, false) ? gp.summary() : "AGBRF goals are off (goal_enabled false in trade_settings.json)") << "\n";
      } else {
        DayState st = lt.ledger.state();
        std::cout << mode << ": " << live_broker.account_id() << ", cash " << py::f(live_broker.cash(), 2) << " " << settings.live_quote << ", "
                  << live_broker.positions().size() << " trader positions, " << st.open_orders().size() << " open orders, kill switch "
                  << (kill.reason().empty() ? "clear" : kill.reason()) << "\n";
      }
      return 0;
    }
    VirtualBroker broker(tp.account_file(mode), settings, clk);
    std::unique_ptr<providers::MarketData> md;
    BarsLoader loader;
    if(!replay.empty()) {
      if(std::filesystem::exists(replay + "/products.jsonl")) broker.set_products(product_rows(bars::read_lines(replay + "/products.jsonl")));
      loader = [replay, now](const std::string &p) {
        std::string f = replay + "/bars/" + p + ".jsonl";
        if(!std::filesystem::exists(f)) throw std::runtime_error(p + " candles: no data");
        std::vector<py::Row> rows;
        for(auto &r : bars::read_lines(f)) {
          int64_t t = records::parse_utc(r.s("start"));
          if(t >= now - 3 * 3600 && t < now) rows.push_back(r);
        }
        if(rows.empty()) throw std::runtime_error(p + " candles: no data");
        return to_bars(rows);
      };
    } else {
      md.reset(new providers::MarketData());
      try { broker.set_products(product_rows(md->products("USD", {"coinbase"}))); }
      catch(const std::exception &e) { std::cerr << "oca_trader: no Coinbase product facts (" << e.what() << "): default size steps, no product rules\n"; }
      std::string var = env.get("OCAvar", env.var());
      providers::MarketData *m = md.get();
      bool paper = mode == "paper";
      loader = [m, var, now, paper, &broker](const std::string &p) {
        bars::BarStore store(*m, var);
        store.now = [now]() { return now; };
        auto rows = store.candles(p, "FIVE_MINUTE", now - 3 * 3600, now);
        if(rows.empty()) throw std::runtime_error(p + " candles: no data");
        if(paper) {      // paper: the live Coinbase book sets the spread the fills pay
          try { broker.set_book(py::loads(m->book(p, 250, {"coinbase"}).dumps())); } catch(...) {}
        }
        return to_bars(rows);
      };
    }
    if(cmd == "hold") {
      HoldTrader h(hold_model, settings, tp, clk, loader, &kill, &broker);
      std::cout << h.run() << "\n";
      return 0;
    }
    if(cmd == "reset-virtual") {
      if(mode != "virtual") throw TradeConfigError("reset-virtual works on the virtual account only, not '" + mode + "'");
      double c = cash ? cash : settings.virtual_cash;
      if(c <= 0) throw TradeConfigError("reset-virtual needs --cash above 0");
      std::string mdir = tp.mode_dir(mode), arch = mdir + "/archive_" + cip_stamp(now);
      std::filesystem::create_directories(arch);
      for(auto &e : std::filesystem::directory_iterator(mdir))
        if(e.is_regular_file() && (e.path().extension() == ".jsonl" || e.path().filename() == "account.json"))
          std::filesystem::rename(e.path(), arch + "/" + e.path().filename().string());
      TradeSettings s2 = settings;
      s2.virtual_cash = c;
      VirtualBroker fresh(tp.account_file(mode), s2, clk);
      std::cout << mode << " account reset to " << py::f(c, 2) << "; the old one is in " << arch << "\n";
      return 0;
    }
    if(replay.empty() && loader) loader = with_fallback(loader, env.get("OCAvar", env.var()), settings, now);
    Trader t(mode, settings, tp, &broker, plan_file.empty() ? tp.plan_file() : plan_file,
             (cmd == "cycle" || cmd == "flatten" || cmd == "kill" || cmd == "manual") ? loader : BarsLoader(), clk, [](int) {});
    if(!replay.empty()) t.sleep_fn = [](int) {};
    else t.sleep_fn = [](int s) { sleep(s); };
    if(replay.empty()) t.regime_file = env.get("OCAvar", env.var()) + "/oca_market/regime.json";   // entry_gates.h regime
    if(replay.empty()) t.news_file = env.get("OCAvar", env.var()) + "/oca_news/breaking.json";     // entry_gates.h news
    t.agent_reads = replay.empty() && mode == "virtual";      // oca_cores/agent.h decisions (only an agent core has them)
    if(replay.empty()) {          // an ai_trader core (agent.own_trades): its agent's trade plan only
      try { t.agent_cfg = oca::cores::agent::agent_config(oca::cores::resolve("").manifest); t.agent_own = true; }
      catch(...) { t.agent_own = false; }     // no registry or manifest: a plain core
    }
    if(cmd == "check") {
      std::cout << mode << ": " << broker.account_id() << ", cash " << py::f(broker.cash(), 2) << ", " << broker.positions().size()
                << " positions, kill switch " << (kill.reason().empty() ? "clear" : kill.reason()) << "\n";
    } else if(cmd == "cycle") std::cout << t.cycle() << "\n";
    else if(cmd == "manual") std::cout << t.work_manual() << "\n";
    else if(cmd == "manual-status") { t.manual.write_status({}); std::cout << read_file(t.manual.dir + "/status.json"); }
    else if(cmd == "flatten") std::cout << t.flatten() << "\n";
    else if(cmd == "kill") std::cout << t.trip(reason, flat) << "\n";
    else if(cmd == "goal") {
      DayState st = t.ledger.state();
      GoalPlan gp;
      std::cout << (t.goal_plan(st, {}, gp, false) ? gp.summary() : "AGBRF goals are off (goal_enabled false in trade_settings.json)") << "\n";
    } else if(cmd == "report") {
      // the trader page (report.py write): the account, every day and trade, what is open now
      namespace TP = oca::pages::trader_page;
      DayState st = t.ledger.state();
      Obj status = Obj::new_dict();
      status.set("kill", Obj::str(kill.reason().empty() ? "clear" : kill.reason())); status.set("cash", Obj::number(broker.cash()));
      const Obj *bsc = broker.state.get("start_cash");
      status.set("start_cash", bsc ? *bsc : Obj::none());
      const Obj *prev = broker.state.get("previous");
      status.set("previous", prev ? *prev : Obj::none());
      Obj orows = Obj::new_list();
      for(Obj *o : st.open_orders()) {
        Obj r = Obj::new_dict();
        std::string side = (*o)["side"].text(), ot = (*o)["order_type"].text();
        for(auto &c : side) c = (char)tolower((unsigned char)c);
        for(auto &c : ot) c = (char)tolower((unsigned char)c);
        r.set("Product", (*o)["product"]); r.set("What", Obj::str((*o)["leg"].pystr() + " " + side + " " + ot)); r.set("Size", (*o)["base_size"]);
        const Obj *lp = o->get("limit_price"), *sp = o->get("stop_price");
        r.set("Limit", lp ? *lp : Obj::none()); r.set("Stop", sp ? *sp : Obj::none()); r.set("Status", (*o)["status"]);
        orows.push(r);
      }
      status.set("open_orders", orows);
      Obj held = Obj::new_dict();
      std::map<std::string, double> prices;
      for(auto &h : st.held()) {
        held.set(h.first, Obj::number(h.second->qty()));
        opt lp = broker.last_price(h.first);
        if(lp) prices[h.first] = *lp;
      }
      status.set("held", held);
      status.set("day_pnl", Obj::number(py::round(st.day_pnl(), 2)));
      GoalPlan gp;
      status.set("goal", Obj::str(t.goal_plan(st, {}, gp, false) ? gp.summary() : "off"));
      clock::Local l = clock::to_et(now);
      char gb[40];
      snprintf(gb, sizeof(gb), "%04d-%02u-%02u %02d:%02d:%02d ET", l.year, l.month, l.day, l.hour, l.minute, l.second);
      std::string generated = gb, rdir = data_dir + "/screeners/cip/trader";
      std::vector<Obj> trades, days;
      TP::collect(tp.mode_dir(mode), t.day_str(), prices, trades, days);
      std::filesystem::create_directories(rdir);
      auto wr = [](const std::string &p, const std::string &txt) { std::string tmp = p + ".tmp"; { std::ofstream f(tmp, std::ios::binary); f << txt; } std::filesystem::rename(tmp, p); };
      std::string html = TP::render(mode, trades, days, status, generated, false);
      wr(rdir + "/cip_trader.inc.html", html);
      if(oca::pages::pub::enabled()) wr(rdir + "/cip_trader_public.inc.html", TP::render(mode, trades, days, status, generated, true));
      wr(rdir + "/cip_trader.html", oca::pages::standalone_page(TP::TITLE, html, std::string("../css/") + oca::pages::CSS_FILE, TP::DESCRIPTION));
      {   // the admin page's trader snapshot (open_crypto's trader_status.json keys, read by the site's
          // oca_admin_page/trader.php): $OCAproc/admin/oca_trader/trader_status.json. Never a key or a secret.
        Obj ts = Obj::new_dict();
        char lg[40];
        snprintf(lg, sizeof(lg), "%04d-%02u-%02uT%02d:%02d:%02d", l.year, l.month, l.day, l.hour, l.minute, l.second);
        ts.set("generated", Obj::str(lg)); ts.set("mode", Obj::str(mode));
        ts.set("live_enabled", Obj::boolean(live_switch_level(tp) == 2));
        ts.set("live_switch", Obj::str(live_switch_name(live_switch_level(tp))));
        const char *le = getenv(LIVE_ENV);
        ts.set("live_env_set", Obj::boolean(le && std::string(le) == "1"));
        Obj k = Obj::new_dict();
        k.set("tripped", Obj::boolean(!kill.reason().empty())); k.set("reason", Obj::str(kill.reason()));
        ts.set("kill", k);
        std::string sf = settings_file.empty() ? tp.settings_file() : settings_file;
        ts.set("settings_file", Obj::str(sf)); ts.set("settings_file_exists", Obj::boolean(std::filesystem::exists(sf)));
        ts.set("settings_problem", Obj::str(""));
        Obj a = Obj::new_dict();
        a.set("exists", Obj::boolean(std::filesystem::exists(tp.account_file(mode)))); a.set("account_file", Obj::str(tp.account_file(mode)));
        const Obj *cr = broker.state.get("created");
        a.set("created", cr ? *cr : Obj::none());
        a.set("start_cash", bsc ? *bsc : Obj::none()); a.set("cash", Obj::number(broker.cash()));
        py::Sum eq;
        eq.add(broker.cash());
        Obj pos = Obj::new_list();
        for(auto &h : st.held()) {
          double q = h.second->qty();
          auto it = prices.find(h.first);
          double px = it != prices.end() ? it->second : h.second->avg_cost();
          eq.add(q * px);
          Obj x = Obj::new_dict();
          x.set("product", Obj::str(h.first)); x.set("qty", Obj::number(q)); x.set("price", Obj::number(px));
          pos.push(x);
        }
        a.set("equity", Obj::number(py::round(eq.value(), 2))); a.set("positions", pos); a.set("open_orders", orows);
        a.set("previous", prev ? *prev : Obj::none());
        Obj today = Obj::new_dict();
        today.set("day", Obj::str(t.day_str())); today.set("day_pnl", Obj::number(py::round(st.day_pnl(prices), 2)));
        today.set("fees", Obj::number(py::round(st.fees(), 2))); today.set("orders_placed", Obj::integer(st.placed));
        today.set("goal", Obj::str(status.get("goal")->text()));
        a.set("today", today);
        ts.set("account", a);
        ts.set("archives", Obj::new_list());
        // under the data root this run used (--data-dir), never another root's proc
        std::string adir = (data_dir == env.data ? env.get("OCAproc", env.proc()) : data_dir + "/proc") + "/admin/oca_trader";
        std::filesystem::create_directories(adir);
        wr(adir + "/trader_status.json", ts.dumps(1));
      }
      auto rows_of = [](const std::vector<Obj> &v) {
        std::vector<py::Row> out;
        for(auto &o : v) {
          py::Row r;
          for(auto &kv : o.dict) {
            const Obj &x = kv.second;
            r[kv.first] = x.kind == Obj::BOOL ? py::Value::boolean(x.b) : x.kind == Obj::INT ? py::Value::integer(x.i) : x.kind == Obj::FLOAT ? py::Value::number(x.f)
                        : x.kind == Obj::STR ? py::Value::str(x.s) : py::Value::null();
          }
          out.push_back(r);
        }
        return out;
      };
      std::vector<std::string> tcols, dcols;
      for(auto &c : TP::TRADE_TABLE()) tcols.push_back(c.key);
      for(auto &c : TP::DAY_TABLE()) dcols.push_back(c.key);
      wr(rdir + "/cip_trader_trades.csv", cip::to_csv(rows_of(trades), tcols));
      wr(rdir + "/cip_trader_days.csv", cip::to_csv(rows_of(days), dcols));
      long long wins = 0, closed = 0;
      for(auto &x : trades) if(x.get("Result")->text() != "Open") { closed++; if(x.get("Result")->text() == "Win") wins++; }
      py::Sum ns, fs_;
      for(auto &d : days) { ns.add(d.get("Net")->num()); fs_.add(d.get("Fees")->num()); }
      Obj head = Obj::new_dict();
      head.set("mode", Obj::str(mode)); head.set("generated", Obj::str(generated)); head.set("days", Obj::integer((long long)days.size()));
      head.set("trades", Obj::integer((long long)trades.size())); head.set("wins", Obj::integer(wins)); head.set("closed", Obj::integer(closed));
      bool none_float = true;
      for(auto &d : days) if(d.get("Net")->kind == Obj::FLOAT) none_float = false;
      head.set("net", none_float ? Obj::integer(0) : Obj::number(py::round(ns.value(), 2)));
      bool none_ffloat = true;
      for(auto &d : days) if(d.get("Fees")->kind == Obj::FLOAT) none_ffloat = false;
      head.set("fees", none_ffloat ? Obj::integer(0) : Obj::number(py::round(fs_.value(), 2)));
      head.set("kill", *status.get("kill")); head.set("start_cash", *status.get("start_cash"));
      wr(rdir + "/cip_trader.json", head.dumps(1) + "\n");
      std::cout << "trader page written to " << rdir << ": " << trades.size() << " trades over " << days.size() << " day(s), net "
                << py::f(head.get("net")->num(), 2) << ", fees " << py::f(head.get("fees")->num(), 2) << "\n";
    } else if(cmd == "status") {
      DayState st = t.ledger.state();
      Obj s = Obj::new_dict();
      s.set("mode", Obj::str(mode)); s.set("day", Obj::str(t.day_str()));
      s.set("kill", Obj::str(kill.reason().empty() ? "clear" : kill.reason())); s.set("account", Obj::str(broker.account_id()));
      s.set("cash", Obj::number(broker.cash())); s.set("start_cash", st.start_cash); s.set("orders_today", Obj::integer(st.placed));
      Obj held = Obj::new_dict();
      for(auto &h : st.held()) { Obj p = Obj::new_list(); p.push(Obj::number(h.second->qty())); p.push(Obj::number(py::round(h.second->avg_cost(), 8))); held.set(h.first, p); }
      s.set("held", held);
      s.set("day_pnl", Obj::number(py::round(st.day_pnl(), 2))); s.set("fees", Obj::number(py::round(st.fees(), 2)));
      std::cout << s.dumps(2) << "\n";
    }
  } catch(const TradeConfigError &e) {
    std::cout << "ERROR: " << e.what() << "\n";
    return 2;
  } catch(const BrokerError &e) {
    std::cout << "BROKER ERROR: " << e.what() << "\n";
    return 1;
  } catch(const oca::cdp::KeyError &e) {
    std::cout << "ERROR: " << e.what() << "\n";
    return 2;
  }
  return 0;
}
