// ----------------------------------------------------------- //
// C++ Source Code File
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
// coinbase_broker_test: the live Coinbase broker (coinbase_broker.h) against a fake Coinbase (no network, no key
// material): key permissions (Transfer refused, no Trade refused), the USDC product ids, increments, the order bodies,
// fills and status mapping, cancels, the reject / rate / auth / infra classes, the own-coins rule and preview mode.
//
//   coinbase_broker_test DIR       (a scratch folder for orders.json); exit 0 = every check passed
// ----------------------------------------------------------- //
#include <iostream>

#include "coinbase_broker.h"

using namespace oca;
using namespace oca::trader;
using json = nlohmann::json;

static int bad = 0, good = 0;
#define CHECK(cond, what) do { if(cond) good++; else { bad++; std::cout << "FAIL " << what << "\n"; } } while(0)

struct Fake {
  json perms = {{"can_view", true}, {"can_trade", true}, {"can_transfer", false}, {"portfolio_uuid", "abcdef12-3456"}, {"portfolio_type", "DEFAULT"}};
  std::vector<std::pair<std::string, std::string>> calls;   // method path, body
  std::map<std::string, CoinbaseBroker::Reply> next;        // path -> a forced answer
  json orders = json::object();
  CoinbaseBroker::Reply operator()(const std::string &m, const std::string &path, const std::string &q, const std::string &body) {
    calls.push_back({m + " " + path + (q.empty() ? "" : "?" + q), body});
    auto f = next.find(path);
    if(f != next.end()) { auto r = f->second; next.erase(f); return r; }
    if(path == "key_permissions") return {200, perms.dump(), ""};
    if(path == "accounts")
      return {200, json({{"accounts", {{{"currency", "USDC"}, {"available_balance", {{"value", "1000.50"}}}, {"hold", {{"value", "100"}}}},
                                      {{"currency", "BTC"}, {"available_balance", {{"value", "0.5"}}}, {"hold", {{"value", "0"}}}},
                                      {{"currency", "SOL"}, {"available_balance", {{"value", "3"}}}, {"hold", {{"value", "1"}}}}}},
                         {"has_next", false}}).dump(), ""};
    if(path.rfind("products/", 0) == 0)
      return {200, json({{"product_id", path.substr(9)}, {"base_increment", "0.001"}, {"quote_increment", "0.01"}, {"base_min_size", "0.001"},
                         {"quote_min_size", "1"}, {"status", "online"}, {"trading_disabled", path.find("BAD") != std::string::npos}}).dump(), ""};
    if(path == "orders") {
      json b = json::parse(body);
      std::string oid = "oid-" + b["client_order_id"].get<std::string>();
      orders[oid] = {{"status", "OPEN"}, {"filled_size", "0"}};
      return {200, json({{"success", true}, {"success_response", {{"order_id", oid}}}}).dump(), ""};
    }
    if(path == "orders/preview") return {200, json({{"errs", json::array()}, {"order_total", "10"}}).dump(), ""};
    if(path.rfind("orders/historical/", 0) == 0) {
      std::string oid = path.substr(18);
      return {200, json({{"order", orders.contains(oid) ? orders[oid] : json::object()}}).dump(), ""};
    }
    if(path == "orders/batch_cancel") return {200, json({{"results", {{{"success", true}}}}}).dump(), ""};
    return {404, "{}", ""};
  }
};

static Obj intent(const std::string &p, const std::string &side, const std::string &type, double size, double limit, double stop, const std::string &cid) {
  OrderIntent o;
  o.product = p; o.leg = side == "BUY" ? "b1" : "t1"; o.side = side; o.order_type = type; o.base_size = size; o.client_order_id = cid;
  if(limit > 0) o.limit_price = limit;
  if(stop > 0) o.stop_price = stop;
  o.purpose = side == "BUY" ? "entry" : "exit";
  return o.record();
}

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: coinbase_broker_test DIR\n"; return 2; }
  std::string dir = argv[1];
  std::filesystem::remove_all(dir);
  cdp::Key key{"organizations/test/apiKeys/test", "not-used-by-the-fake", "test"};
  TradeSettings s;                       // live_quote USDC
  std::map<std::string, double> mine = {{"SOL-USD", 2.0}};
  auto own = [&]() { return mine; };
  auto fake = std::make_shared<Fake>();
  auto tr = [fake](const std::string &m, const std::string &p, const std::string &q, const std::string &b) { return (*fake)(m, p, q, b); };

  // permissions
  { auto f = std::make_shared<Fake>(); f->perms["can_transfer"] = true;
    bool refused = false;
    try { CoinbaseBroker b(key, s, dir, own, false, [f](const std::string &m, const std::string &p, const std::string &q, const std::string &bd) { return (*f)(m, p, q, bd); }); }
    catch(const TradeConfigError &) { refused = true; }
    CHECK(refused, "a Transfer key is refused"); }
  { auto f = std::make_shared<Fake>(); f->perms["can_trade"] = false;
    bool refused = false;
    try { CoinbaseBroker b(key, s, dir, own, false, [f](const std::string &m, const std::string &p, const std::string &q, const std::string &bd) { return (*f)(m, p, q, bd); }); }
    catch(const TradeConfigError &) { refused = true; }
    CHECK(refused, "a key without Trade is refused for live");
    bool ok = true;
    try { CoinbaseBroker b(key, s, dir, own, true, [f](const std::string &m, const std::string &p, const std::string &q, const std::string &bd) { return (*f)(m, p, q, bd); }); }
    catch(...) { ok = false; }
    CHECK(ok, "a View key is enough for preview"); }

  CoinbaseBroker b(key, s, dir, own, false, tr);
  CHECK(b.account_id().find("abcdef12") != std::string::npos && b.account_id().find("USDC") != std::string::npos, "account id");
  CHECK(b.cash() == 1000.5, "cash = available USDC");
  CHECK(b.total_cash_obj().num() == 1100.5, "total cash = available + hold");
  auto pos = b.positions();
  CHECK(pos.size() == 1 && pos["SOL-USD"] == 2.0, "positions: only the trader's own SOL (2 of 4), never the owner's BTC");
  CHECK(b.coinbase_id("SOL-USD") == "SOL-USDC", "USDC product id");
  OrderIntent oi; oi.product = "SOL-USD"; oi.side = "BUY"; oi.order_type = "LIMIT"; oi.base_size = 1.23456; oi.limit_price = 101.239; oi.client_order_id = "x";
  OrderIntent n = b.normalize(oi);
  CHECK(n.base_size == 1.234 && *n.limit_price == 101.23, "normalize: size down to 0.001, buy price down to 0.01");
  CHECK(b.round_price("SOL-USD", 101.231, "sell") == 101.24, "sell targets round up");
  CHECK(b.product_problem("SOL-USD").empty() && !b.product_problem("BAD-USD").empty(), "product problems");

  // a limit buy
  Obj r = b.place(intent("SOL-USD", "BUY", "LIMIT", 0.5, 100, 0, "oca261120SOLb1"));
  CHECK(r.get("order_id")->text() == "oid-oca261120SOLb1", "placed order id");
  json body = json::parse(fake->calls.back().second);
  CHECK(body["product_id"] == "SOL-USDC" && body["order_configuration"]["limit_limit_gtc"]["limit_price"] == "100" &&
        body["order_configuration"]["limit_limit_gtc"]["base_size"] == "0.5", "limit buy body");
  Obj d;
  CHECK(b.order("oca261120SOLb1", d) && d.get("status")->text() == "OPEN", "order status OPEN");
  fake->orders["oid-oca261120SOLb1"] = {{"status", "FILLED"}, {"filled_size", "0.5"}, {"average_filled_price", "99.5"}, {"total_fees", "0.3"}};
  CHECK(b.order("oca261120SOLb1", d) && d.get("status")->text() == "FILLED" && d.get("filled_price")->num() == 99.5 && d.get("fee")->num() == 0.3, "a fill");
  // the ids survive a new broker (a later cycle)
  { CoinbaseBroker b2(key, s, dir, own, false, tr); Obj d2; CHECK(b2.order("oca261120SOLb1", d2) && d2.get("status")->text() == "FILLED", "order ids kept in orders.json"); }
  // a bracket exit and a market flatten of the trader's own coins
  b.place(intent("SOL-USD", "SELL", "BRACKET", 2.0, 110, 95, "oca261120SOLt1"));
  body = json::parse(fake->calls.back().second);
  CHECK(body["order_configuration"]["trigger_bracket_gtc"]["stop_trigger_price"] == "95", "bracket body");
  // the own-coins rule: selling more than the ledgers bought is refused before Coinbase sees it
  size_t n_calls = fake->calls.size();
  bool refused = false; std::string cls;
  try { b.place(intent("SOL-USD", "SELL", "MARKET", 3.0, 0, 0, "oca261120SOLfl")); } catch(const BrokerError &e) { refused = true; cls = e.error_class; }
  CHECK(refused && cls == "reject" && fake->calls.size() == n_calls, "never sells more than its own coins (3 > 2)");
  refused = false;
  try { b.place(intent("BTC-USD", "SELL", "MARKET", 0.1, 0, 0, "oca261120BTCfl")); } catch(const BrokerError &e) { refused = true; }
  CHECK(refused, "never sells the owner's BTC");
  // cancel
  b.cancel("oca261120SOLt1");
  CHECK(fake->calls.back().first == "POST orders/batch_cancel" && fake->calls.back().second.find("oid-oca261120SOLt1") != std::string::npos, "cancel body");
  // error classes
  auto cls_of = [&](long status, const std::string &body2) {
    fake->next["orders"] = {status, body2, ""};
    try { b.place(intent("SOL-USD", "BUY", "LIMIT", 0.5, 100, 0, "c" + std::to_string(status))); } catch(const BrokerError &e) { return e.error_class + ":" + e.code; }
    return std::string("none");
  };
  CHECK(cls_of(200, json({{"success", false}, {"error_response", {{"error", "INSUFFICIENT_FUND"}, {"message", "no"}}}}).dump()) == "reject:INSUFFICIENT_FUND", "refused order = reject");
  CHECK(cls_of(400, "{\"error\": \"INVALID_ARGUMENT\"}").rfind("reject", 0) == 0, "400 = reject");
  CHECK(cls_of(429, "{}").rfind("rate", 0) == 0, "429 = rate");
  CHECK(cls_of(401, "{}").rfind("auth", 0) == 0, "401 = auth");
  CHECK(cls_of(503, "{}").rfind("infra", 0) == 0, "503 = infra");
  fake->next["orders"] = {0, "", "timeout"};
  try { b.place(intent("SOL-USD", "BUY", "LIMIT", 0.5, 100, 0, "ct")); CHECK(false, "timeout throws"); } catch(const BrokerError &e) { CHECK(e.error_class == "infra", "timeout = infra"); }
  // the hard cap per order (live_max_order_dollars 300): 4 x 100 = 400 is refused before Coinbase
  n_calls = fake->calls.size();
  refused = false;
  try { b.place(intent("SOL-USD", "BUY", "LIMIT", 4, 100, 0, "big")); } catch(const BrokerError &e) { refused = e.error_class == "reject" && e.code == "OVER_ORDER_CAP"; }
  CHECK(refused && fake->calls.size() <= n_calls + 1, "a BUY over live_max_order_dollars is refused");
  // a market buy (a manual ticket's) with no last price yet: the cap cannot be checked, so it is refused
  {
    CoinbaseBroker nb(key, s, dir + "/nolast", own, false, tr);
    refused = false;
    try { nb.place(intent("SOL-USD", "BUY", "MARKET", 1, 0, 0, "mkt")); } catch(const BrokerError &e) { refused = e.error_class == "reject" && e.code == "OVER_ORDER_CAP"; }
    CHECK(refused, "a market BUY with no price to check the cap is refused");
  }
  // minimums
  refused = false;
  try { b.place(intent("SOL-USD", "BUY", "LIMIT", 0.0001, 100, 0, "small")); } catch(const BrokerError &e) { refused = e.error_class == "reject"; }
  CHECK(refused, "under the minimum size = reject");
  // preview: nothing placed, CANCELLED, preview errors = reject
  CoinbaseBroker pv(key, s, dir + "/preview", own, true, tr);
  n_calls = fake->calls.size();
  Obj pr = pv.place(intent("SOL-USD", "BUY", "LIMIT", 0.5, 100, 0, "pv1"));
  CHECK(fake->calls.back().first == "POST orders/preview" && pr.get("order_id")->text() == "preview-pv1", "preview sends to orders/preview");
  bool placed = false;
  for(size_t i = n_calls; i < fake->calls.size(); i++) if(fake->calls[i].first == "POST orders") placed = true;
  CHECK(!placed, "preview never places");
  CHECK(pv.order("pv1", d) && d.get("status")->text() == "CANCELLED", "a preview reads CANCELLED");
  fake->next["orders/preview"] = {200, json({{"errs", {"PREVIEW_INSUFFICIENT_FUND"}}}).dump(), ""};
  refused = false;
  try { pv.place(intent("SOL-USD", "BUY", "LIMIT", 0.5, 100, 0, "pv2")); } catch(const BrokerError &e) { refused = e.error_class == "reject" && e.code == "PREVIEW_INSUFFICIENT_FUND"; }
  CHECK(refused, "a preview error = reject with its code");
  std::cout << "coinbase broker test: " << good << " passed, " << bad << " failed\n";
  return bad ? 1 : 0;
}
