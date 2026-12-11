// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/21/2026
// Date Last Modified: 11/21/2026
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
// trader_safety_test: the real money safety items of the 11/21 review against a fake Coinbase (no network, no key
// material): a place that times out after Coinbase made the order is kept as place_unknown and adopted (S3), an
// unknown place that Coinbase never made becomes final after 15 minutes, the coin waits meanwhile; the per-order cap
// is never over live_max_position_dollars and the live_* ceilings refuse a settings file (S5); orders.json that
// cannot be written is an error, never a silent loss (S6); manual live buys keep the live limits (S4).
//
//   trader_safety_test DIR       (a scratch folder); exit 0 = every check passed
// ----------------------------------------------------------- //
#include <iostream>

#include "coinbase_broker.h"
#include "trader.h"

using namespace oca;
using namespace oca::trader;
using json = nlohmann::json;

static int bad = 0, good = 0;
#define CHECK(cond, what) do { if(cond) good++; else { bad++; std::cout << "FAIL " << what << "\n"; } } while(0)

// a fake Coinbase that can make an order and lose the answer (lose_next_place: the reply is a timeout)
struct Fake {
  json perms = {{"can_view", true}, {"can_trade", true}, {"can_transfer", false}, {"portfolio_uuid", "abcdef12-3456"}};
  json orders = json::object();          // order_id -> order record (with client_order_id, product_id)
  bool lose_next_place = false;
  int places = 0;
  CoinbaseBroker::Reply operator()(const std::string &, const std::string &path, const std::string &q, const std::string &body) {
    if(path == "key_permissions") return {200, perms.dump(), ""};
    if(path == "accounts")
      return {200, json({{"accounts", {{{"currency", "USDC"}, {"available_balance", {{"value", "1000"}}}, {"hold", {{"value", "0"}}}}}}, {"has_next", false}}).dump(), ""};
    if(path.rfind("products/", 0) == 0)
      return {200, json({{"product_id", path.substr(9)}, {"base_increment", "0.001"}, {"quote_increment", "0.01"}, {"base_min_size", "0.001"},
                         {"quote_min_size", "1"}, {"status", "online"}}).dump(), ""};
    if(path == "orders") {
      json b = json::parse(body);
      std::string cid = b["client_order_id"], oid = "oid-" + cid;
      orders[oid] = {{"order_id", oid}, {"client_order_id", cid}, {"product_id", b["product_id"]}, {"status", "OPEN"}, {"filled_size", "0"}};
      places++;
      if(lose_next_place) { lose_next_place = false; return {0, "", "timeout"}; }
      return {200, json({{"success", true}, {"success_response", {{"order_id", oid}}}}).dump(), ""};
    }
    if(path == "orders/historical/batch") {
      json list = json::array();
      for(auto &kv : orders.items()) if(q.find("product_ids=" + kv.value()["product_id"].get<std::string>()) != std::string::npos) list.push_back(kv.value());
      return {200, json({{"orders", list}, {"has_next", false}}).dump(), ""};
    }
    if(path.rfind("orders/historical/", 0) == 0) {
      std::string oid = path.substr(18);
      return {200, json({{"order", orders.contains(oid) ? orders[oid] : json::object()}}).dump(), ""};
    }
    if(path == "orders/batch_cancel") return {200, json({{"results", {{{"success", true}}}}}).dump(), ""};
    return {404, "{}", ""};
  }
};

static OrderIntent buy(const std::string &cid, double size, double limit) {
  OrderIntent o;
  o.product = "SOL-USD"; o.leg = "b1"; o.side = "BUY"; o.order_type = "LIMIT"; o.base_size = size; o.limit_price = limit;
  o.client_order_id = cid; o.purpose = "entry";
  return o;
}

static bool refuses(const std::string &file, const std::string &text) {
  { std::ofstream f(file); f << text; }
  try { TradeSettings::load(file); } catch(const TradeConfigError &) { return true; }
  return false;
}

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: trader_safety_test DIR\n"; return 2; }
  std::string dir = argv[1];
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  cdp::Key key{"organizations/test/apiKeys/test", "not-used-by-the-fake", "test"};
  auto fake = std::make_shared<Fake>();
  auto tr = [fake](const std::string &m, const std::string &p, const std::string &q, const std::string &b) { return (*fake)(m, p, q, b); };
  TradeSettings s = TradeSettings().for_mode("live");
  std::map<std::string, double> mine;
  auto own = [&]() { return mine; };

  // ---- S5: the per-order cap and the ceilings ----
  {
    TradeSettings c = s;
    c.live_max_order_dollars = 260; c.live_max_position_dollars = 250;
    CHECK(c.live_order_cap() == 250, "the per-order cap is never over live_max_position_dollars");
    CoinbaseBroker b(key, c, dir + "/cap", own, false, tr);
    b.update({});
    bool refused = false;
    try { b.place(buy("cap1", 2.55, 100).record()); } catch(const BrokerError &e) { refused = e.code == "OVER_ORDER_CAP"; }
    CHECK(refused, "a 255 BUY is refused under order cap 260 / position cap 250");
    std::string f = dir + "/ts.json";
    CHECK(refuses(f, "{\"live_max_order_dollars\": 5000}"), "live_max_order_dollars over its ceiling is refused");
    CHECK(refuses(f, "{\"live_max_daily_loss\": -1}"), "a negative live limit is refused");
    CHECK(refuses(f, "{\"max_total_exposure\": -5}"), "a negative limit is refused");
    CHECK(!refuses(f, "{\"live_max_total_exposure\": 500, \"live_max_position_dollars\": 250, \"live_max_open_positions\": 2, "
                      "\"live_max_risk_per_trade\": 10, \"live_max_daily_loss\": 50, \"live_max_orders_per_day\": 20, \"live_goal_amount\": 10, "
                      "\"live_goal_base_capital\": 500, \"live_max_order_dollars\": 260}"), "today's live limits load");
    CHECK(!refuses(f, "{}"), "the defaults load");
  }

  // ---- S6: orders.json that cannot be written ----
  {
    std::string blocker = dir + "/blocker";
    { std::ofstream(blocker) << "a file where the mode folder should be"; }
    CoinbaseBroker b(key, s, blocker + "/live", own, false, tr);
    b.update({});
    std::string cls, code;
    try { b.place(buy("w1", 0.5, 100).record()); } catch(const BrokerError &e) { cls = e.error_class; code = e.code; }
    CHECK(cls == "infra" && code == "LOCAL_WRITE", "an orders.json that cannot be written is an infra error (LOCAL_WRITE)");
    CHECK(b.place_may_survive_errors(), "the live broker says a failed place may have made the order");
    CoinbaseBroker pv(key, s, dir + "/pv", own, true, tr);
    CHECK(!pv.place_may_survive_errors(), "preview never makes an order");
  }

  // ---- S3: place_unknown, adopted ----
  TradePaths tp{dir + "/data"};
  tp.create("live");
  int64_t t0 = 1795000000;      // a fixed instant
  {
    CoinbaseBroker b(key, s, tp.mode_dir("live"), own, false, tr);
    Trader t("live", s, tp, &b, dir + "/no_plan.csv", BarsLoader(), [t0]() { return t0; }, [](int) {});
    t.log = [](const std::string &) {};
    fake->lose_next_place = true;
    int before = fake->places;
    bool threw = false;
    try { t.place(buy("oca261121SOLb1", 0.5, 100)); } catch(const BrokerError &e) { threw = e.error_class == "infra"; }
    CHECK(threw && fake->places == before + 1, "a place that times out throws infra (Coinbase made the order)");
    CHECK(t.unknown_places().size() == 1 && t.unknown_place_products().count("SOL-USD"), "the intent is kept as place_unknown");
    CHECK(!t.ledger.state().order("oca261121SOLb1"), "not in the ledger's orders yet");
  }
  {
    CoinbaseBroker b(key, s, tp.mode_dir("live"), own, false, tr);       // the next cycle: a new process
    Trader t("live", s, tp, &b, dir + "/no_plan.csv", BarsLoader(), [t0]() { return t0 + 60; }, [](int) {});
    t.log = [](const std::string &) {};
    auto adopted = t.adopt_unknown_places();
    CHECK(adopted.size() == 1 && adopted[0] == "oca261121SOLb1", "the next pass finds the order at Coinbase and adopts it");
    DayState st = t.ledger.state();
    Obj *o = st.order("oca261121SOLb1");
    CHECK(o && (*o)["order_id"].text() == "oid-oca261121SOLb1", "adopted with the Coinbase order id");
    CHECK(t.unknown_places().empty(), "resolved");
    Obj d;
    CHECK(b.order("oca261121SOLb1", d) && d.get("status")->text() == "OPEN", "orders.json now maps it (cancel and read work)");
    fake->orders["oid-oca261121SOLb1"]["status"] = "FILLED";
    fake->orders["oid-oca261121SOLb1"]["filled_size"] = "0.5";
    fake->orders["oid-oca261121SOLb1"]["average_filled_price"] = "100";
    t.sync();
    CHECK(t.ledger.state().holds("SOL-USD"), "a fill after the timeout is the trader's own (exits and the flatten see it)");
  }
  // ---- S3: place_unknown that Coinbase never made ----
  {
    auto f2 = std::make_shared<Fake>();
    auto tr2 = [f2](const std::string &m, const std::string &p, const std::string &q, const std::string &b) {
      if(p == "orders") return CoinbaseBroker::Reply{0, "", "network"};      // the request never arrived
      return (*f2)(m, p, q, b);
    };
    TradePaths tp2{dir + "/data2"};
    tp2.create("live");
    {
      CoinbaseBroker b(key, s, tp2.mode_dir("live"), own, false, tr2);
      Trader t("live", s, tp2, &b, dir + "/no_plan.csv", BarsLoader(), [t0]() { return t0; }, [](int) {});
      t.log = [](const std::string &) {};
      try { t.place(buy("oca261121ETHb1", 0.01, 100)); } catch(const BrokerError &) {}
      t.adopt_unknown_places();
      CHECK(t.unknown_places().size() == 1, "not found at once: still unknown (Coinbase may be slow to list it)");
    }
    {
      CoinbaseBroker b(key, s, tp2.mode_dir("live"), own, false, tr2);
      Trader t("live", s, tp2, &b, dir + "/no_plan.csv", BarsLoader(), [t0]() { return t0 + 16 * 60; }, [](int) {});
      t.log = [](const std::string &) {};
      t.adopt_unknown_places();
      CHECK(t.unknown_places().empty() && !t.ledger.state().order("oca261121ETHb1"), "not found 15 minutes later: final, nothing adopted");
    }
  }
  // ---- the virtual broker is unchanged: no place_unknown ----
  {
    struct V : Broker {
      std::string account_id() const override { return "v"; }
      double cash() override { return 0; }
      Obj total_cash_obj() override { return Obj::number(0); }
      std::map<std::string, double> positions() override { return {}; }
      void update(const std::vector<std::pair<std::string, Bars>> &) override {}
      double size_step_of(const std::string &, std::optional<double>) override { return 0.001; }
      double round_price(const std::string &, double p, const std::string &) override { return p; }
      OrderIntent normalize(const OrderIntent &in) override { return in; }
      std::string product_problem(const std::string &) override { return ""; }
      Obj place(const Obj &) override { throw BrokerError("simulated", Obj::none(), "SIM", "infra"); }
      bool order(const std::string &, Obj &) override { return false; }
      void cancel(const std::string &) override {}
    } v;
    TradePaths tp3{dir + "/data3"};
    tp3.create("virtual");
    Trader t("virtual", TradeSettings(), tp3, &v, dir + "/no_plan.csv", BarsLoader(), [t0]() { return t0; }, [](int) {});
    try { t.place(buy("v1", 1, 1)); } catch(const BrokerError &) {}
    CHECK(t.unknown_places().empty(), "a virtual broker's simulated error writes no place_unknown (parity with oca_public)");
  }

  // ---- S4: manual live buys keep the live limits ----
  {
    TradeSettings c = s;
    c.max_total_exposure = 500; c.max_orders_per_day = 20;     // live_settings() put the live_* limits here
    TradePaths tp4{dir + "/data4"};
    tp4.create("live");
    CoinbaseBroker b(key, c, tp4.mode_dir("live"), own, false, tr);
    Trader t("live", c, tp4, &b, dir + "/no_plan.csv", BarsLoader(), [t0]() { return t0; }, [](int) {});
    CHECK(t.manual.limits != nullptr, "a live trader gives its manual tickets the live limits");
    CHECK(t.manual.live_limit_problem(buy("m1", 2, 100)).empty(), "a 200 manual buy is inside 500");
    CHECK(!t.manual.live_limit_problem(buy("m2", 6, 100)).empty(), "a 600 manual buy is over live_max_total_exposure 500");
    TradePaths tp5{dir + "/data5"};
    tp5.create("virtual");
    struct V2 : Broker {
      std::string account_id() const override { return "v"; }
      double cash() override { return 0; }
      Obj total_cash_obj() override { return Obj::number(0); }
      std::map<std::string, double> positions() override { return {}; }
      void update(const std::vector<std::pair<std::string, Bars>> &) override {}
      double size_step_of(const std::string &, std::optional<double>) override { return 0.001; }
      double round_price(const std::string &, double p, const std::string &) override { return p; }
      OrderIntent normalize(const OrderIntent &in) override { return in; }
      std::string product_problem(const std::string &) override { return ""; }
      Obj place(const Obj &) override { return Obj::new_dict(); }
      bool order(const std::string &, Obj &) override { return false; }
      void cancel(const std::string &) override {}
    } v2;
    Trader tv("virtual", TradeSettings(), tp5, &v2, dir + "/no_plan.csv", BarsLoader(), [t0]() { return t0; }, [](int) {});
    CHECK(tv.manual.limits == nullptr && tv.manual.live_limit_problem(buy("m3", 600, 100)).empty(), "virtual manual tickets are unchanged");
  }

  // ---- the live-only master kill switch (automate/kill_all_oca.sh): trading/KILL_live ----
  {
    TradePaths tk{dir + "/data_kill"};
    tk.create("live");
    tk.create("live_preview");
    tk.create("virtual");
    tk.create("paper");
    std::string lk = tk.root() + "/KILL_live";
    { std::ofstream f(lk); f << "{\"reason\": \"kill_all_oca test\", \"time\": \"2026-11-23T00:00:00\"}\n"; }
    CHECK(tk.live_kill_file("live") == lk && tk.live_kill_file("live_preview") == lk, "live and live_preview read KILL_live");
    CHECK(tk.live_kill_file("virtual").empty() && tk.live_kill_file("paper").empty(), "virtual and paper do not read KILL_live");
    KillSwitch kl{tk.kill_file(), tk.live_kill_file("live")}, kp{tk.kill_file(), tk.live_kill_file("live_preview")};
    KillSwitch kv{tk.kill_file(), tk.live_kill_file("virtual")}, kpa{tk.kill_file(), tk.live_kill_file("paper")};
    CHECK(kl.tripped() && kp.tripped(), "KILL_live stops the live and live_preview units");
    CHECK(kl.reason().find("kill_all_oca test") != std::string::npos, "the live unit names the KILL_live reason");
    CHECK(!kv.tripped() && !kpa.tripped(), "KILL_live leaves virtual and paper trading");
    CHECK(kl.clear().empty() && std::filesystem::exists(lk), "unkill (trading/KILL) never clears KILL_live");
    Trader tl("live", s, tk, nullptr, dir + "/no_plan.csv", BarsLoader(), [t0]() { return t0; }, [](int) {});
    Trader tv("virtual", TradeSettings(), tk, nullptr, dir + "/no_plan.csv", BarsLoader(), [t0]() { return t0; }, [](int) {});
    CHECK(tl.kill.tripped() && !tv.kill.tripped(), "the live Trader holds on KILL_live, the virtual Trader does not");
    std::filesystem::remove(lk);
    CHECK(!kl.tripped(), "removing KILL_live clears the live units");
  }

  // ---- the regime gate (owner 11/23): no new longs in a bear regime; live keeps record ----
  {
    std::string f = dir + "/ts_regime.json";
    CHECK(refuses(f, "{\"regime_gate\": \"maybe\"}"), "regime_gate must be record, block or off");
    CHECK(!refuses(f, "{\"regime_gate\": \"block\"}"), "regime_gate block loads");
    TradeSettings b = TradeSettings::load(f);
    CHECK(b.regime_gate == "block" && b.for_mode("virtual").regime_gate == "block", "virtual keeps regime_gate block");
    CHECK(b.for_mode("live").regime_gate == "record" && b.for_mode("live_preview").regime_gate == "record",
          "live and live_preview keep regime_gate's default (record)");
    std::string rf = dir + "/regime.json";
    RegimeFlag rg;
    { std::ofstream o(rf); o << "{\"state\": \"bear\", \"computed_state\": \"bear\", \"drawdown_pct\": 37.46}"; }
    CHECK(bear_regime(rf, rg) && rg.state == "bear" && rg.drawdown_pct == 37.46 && rg.reason.find("37.5% under") != std::string::npos,
          "a bear regime file flags, with the drawdown in the reason");
    { std::ofstream o(rf); o << "{\"state\": \"winter\", \"drawdown_pct\": 51.68}"; }
    RegimeFlag rw;
    CHECK(bear_regime(rf, rw) && rw.state == "winter" && rw.reason.rfind("crypto winter: BTC 51.7% under", 0) == 0,
          "a crypto winter flags too (regime v2)");
    { std::ofstream o(rf); o << "{\"state\": \"correction\", \"computed_state\": \"bear\", \"override\": \"correction\"}"; }
    RegimeFlag rc;
    CHECK(!bear_regime(rf, rc), "the state (the override when set) decides, not computed_state");
    { std::ofstream o(rf); o << "not json"; }
    CHECK(!bear_regime(rf, rc) && !bear_regime(dir + "/missing.json", rc) && !bear_regime("", rc),
          "a bad, missing or unset regime file flags nothing");
  }

  // ---- regime overlays (11/24): trade_settings_<state>.json over the file, risk keys only, never live ----
  {
    std::string od = dir + "/overlay";
    std::filesystem::create_directories(od);
    std::string base = od + "/trade_settings.json";
    { std::ofstream o(base); o << "{\"max_risk_per_trade\": 400, \"maker_fee_pct\": 0.4}"; }
    { std::ofstream o(od + "/trade_settings_winter.json"); o << "{\"max_risk_per_trade\": 100, \"max_orders_per_day\": 4}"; }
    TradeSettings w = TradeSettings::load(base, "winter");
    CHECK(w.max_risk_per_trade == 100 && w.max_orders_per_day == 4 && w.maker_fee_pct == 0.4 && w.overlay == "trade_settings_winter.json",
          "the winter overlay's keys lie over the settings file");
    CHECK(TradeSettings::load(base, "bull").overlay.empty() && TradeSettings::load(base).max_risk_per_trade == 400,
          "no overlay file for the state, or no state: the file alone");
    TradeSettings lv = w.for_mode("live");
    CHECK(lv.overlay.empty() && lv.max_orders_per_day == TradeSettings().live_max_orders_per_day, "live never takes an overlay");
    { std::ofstream o(od + "/trade_settings_bear.json"); o << "{\"maker_fee_pct\": 0.1}"; }
    bool refused = false;
    try { TradeSettings::load(base, "bear"); } catch(const TradeConfigError &) { refused = true; }
    CHECK(refused, "an overlay may hold only risk keys");
  }

  // ---- peak overlays (11/25, OSA's session overlays): layers of risk keys over the settings, never live ----
  {
    std::string od = dir + "/peak";
    std::filesystem::create_directories(od);
    std::string f = od + "/trade_settings.json";
    CHECK(refuses(f, "{\"peak_overlays\": {\"night\": {}}}"), "an unknown peak layer is refused");
    CHECK(refuses(f, "{\"peak_overlays\": {\"peak\": {\"maker_fee_pct\": 0.1}}}"), "a peak layer may hold only risk keys");
    CHECK(refuses(f, "{\"peak_overlays\": {\"peak\": {\"live_max_risk_per_trade\": 1}}}"), "a peak layer never holds a live_* key");
    CHECK(refuses(f, "{\"peak_overlays\": [1]}"), "peak_overlays must be an object");
    { std::ofstream o(od + "/trade_settings_winter.json"); o << "{\"max_risk_per_trade\": 100, \"max_open_positions\": 2}"; }
    { std::ofstream o(f); o << "{\"max_risk_per_trade\": 400, \"max_orders_per_day\": 9, \"peak_overlays\": {\"peak\": {}, "
                               "\"off_peak\": {\"max_risk_per_trade\": 25, \"max_spread_pct\": 0.3}, \"weekend\": {\"max_open_positions\": 1}}}"; }
    TradeSettings w = TradeSettings::load(f, "winter");
    TradeSettings op = w.with_peak_layer("off_peak"), pk = w.with_peak_layer("peak"), sh = w.with_peak_layer("shoulder");
    CHECK(op.max_risk_per_trade == 25 && op.max_spread_pct == 0.3 && op.max_open_positions == 2 && op.max_orders_per_day == 9 &&
          op.peak_layer == "off_peak" && op.overlay == "trade_settings_winter.json", "the off_peak layer lies over the winter overlay");
    CHECK(pk.max_risk_per_trade == 100 && pk.peak_layer == "peak" && sh.max_risk_per_trade == 100 && sh.peak_layer.empty(),
          "an empty layer or a layer not set leaves the settings");
    CHECK(op.with_peak_layer("weekend").max_risk_per_trade == 100 && op.with_peak_layer("weekend").max_open_positions == 1,
          "a layer starts from the settings without a layer");
    CHECK(w.for_mode("live").peak_overlays.empty() && w.for_mode("live").with_peak_layer("off_peak").peak_layer.empty(),
          "live never takes a peak layer");
    std::vector<double> act(168, 0.5);
    act[9] = 1.3; act[10] = 2.0; act[11] = 1.2;          // Monday 09:00-12:00 ET
    CHECK(peak_layer_for(act, 10, false) == "peak" && peak_layer_for(act, 11, false) == "peak" && peak_layer_for(act, 8, false) == "shoulder" &&
          peak_layer_for(act, 12, false) == "shoulder" && peak_layer_for(act, 13, false) == "off_peak" && peak_layer_for(act, 7, false) == "off_peak",
          "peak, shoulder (the hour before and after) and off_peak");
    CHECK(peak_layer_for(act, 5 * 24 + 10, true) == "weekend" && peak_layer_for(act, 5 * 24 + 10, false) == "off_peak" &&
          peak_layer_for(act, 4 * 24 + 10, true) == "off_peak", "the weekend layer on Saturday and Sunday only when set");
    CHECK(peak_layer_for({}, 10, false).empty() && peak_layer_for(std::vector<double>(168, 0.5), 10, false).empty(),
          "no profile or no peak hour: no layer");
    { std::ofstream o(od + "/cip_peak_hours.csv"); o << "how,day,hour,label,activity\n10,Mon,10,Mon 10:00,1.8\nbad,x,x,x,x\n11,Mon,11,\"Mon, 11:00\",0.4\n"; }
    auto pa = peak_activity(od + "/cip_peak_hours.csv");
    CHECK(pa.size() == 168 && pa[10] == 1.8 && pa[11] == 0.4 && std::isnan(pa[12]) && peak_activity(od + "/none.csv").empty(),
          "the market profile's activity per hour of the week from cip_peak_hours.csv");
  }

  // ---- session limit (11/24): max_losses_per_day; live keeps 0 (off) ----
  {
    std::string f = dir + "/ts_losses.json";
    CHECK(refuses(f, "{\"max_losses_per_day\": -1}"), "max_losses_per_day under 0 is refused");
    { std::ofstream o(f); o << "{\"max_losses_per_day\": 2}"; }
    TradeSettings m = TradeSettings::load(f);
    CHECK(m.max_losses_per_day == 2 && m.for_mode("live").max_losses_per_day == 0, "max_losses_per_day loads; live keeps 0");
  }

  // ---- the AI agent core's drops (11/24): the newest applied decision of the day, fresh only ----
  {
    std::string ad = dir + "/agentroot/agent/2026-11-24";
    std::filesystem::create_directories(ad);
    { std::ofstream o(ad + "/pick_review_2145.json"); o << "{}"; }
    { std::ofstream o(ad + "/decisions.jsonl");
      o << "{\"status\": \"applied\", \"decision\": \"pick_review_2145.json\", \"drops\": {\"BBB-USD\": \"bad headline\"}}\n"
        << "{\"status\": \"refused\", \"decision\": \"pick_review_2150.json\", \"drops\": {}}\n"; }
    int64_t tnow = (int64_t)time(nullptr);
    auto d = cores::agent::decision_drops(dir + "/agentroot", "2026-11-24", tnow);
    CHECK(d.size() == 1 && d["BBB-USD"] == "bad headline", "the newest applied decision's drops (a later refused one is skipped)");
    CHECK(cores::agent::decision_drops(dir + "/agentroot", "2026-11-24", tnow + 91 * 60).empty(), "a decision older than 90 min is not applied");
    CHECK(cores::agent::decision_drops(dir + "/nothing", "2026-11-24", tnow).empty(), "no agent folder: no drops");
  }

  std::cout << "trader safety test: " << good << " passed, " << bad << " failed\n";
  return bad ? 1 : 0;
}
