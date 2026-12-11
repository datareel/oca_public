// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/20/2026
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
// coinbase_broker.h: the live Coinbase Advanced Trade account as the trader's broker (open_crypto's
// broker/coinbase_live.py carried over to C++ and the Broker interface, broker.h). Spot only; futures shorts stay
// virtual until their own go.
//
//   orders     LIMIT buys (limit_limit_gtc), BRACKET sells (trigger_bracket_gtc: a limit at the target with a stop
//              trigger, Coinbase's one-cancels-the-other), MARKET sells for the flatten (market_market_ioc). Sizes and
//              prices go to the product's base_increment / quote_increment; coins that are disabled, cancel only,
//              limit only, post only or view only are refused.
//   quote      live_quote (trade_settings.json, USD or USDC): with USDC, SOL-USD of the plan trades as SOL-USDC.
//   key        the trade key from the environment (cdp_auth.h, EPDB group coinbase-trade); a key with Transfer
//              permission is refused, a key without Trade permission is refused unless the broker only previews.
//   order cap  a BUY over live_max_order_dollars (size x limit price; never more than live_max_position_dollars) is
//              refused before Coinbase sees it
//   unknown    a POST /orders that fails on a timeout / network / 5xx may have made the order: the trader keeps it as
//              place_unknown and find_order looks the client order id up in the product's orders (review 11/21 S3)
//   own coins  positions() counts only what the trader's ledger bought (OwnCoins): coins personal holds himself are never
//              part of a position, so the trader never sells them (owner 11/19).
//   preview    preview=true sends each order to POST /orders/preview (Coinbase checks it, nothing is placed) and
//              reports it CANCELLED with the preview's answer: the live_preview mode.
//   errors     an order Coinbase refuses (400, success false, preview errors) is error_class 'reject' (the trader
//              skips the coin for the day); 429 'rate'; 401 / 403 'auth'; network and 5xx 'infra'.
//
// The order ids (client_order_id -> Coinbase order_id) are kept in the mode folder's orders.json, so a later cycle can
// read or cancel an order. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_COINBASE_BROKER_H__
#define __OCA_TRADER_COINBASE_BROKER_H__

#include <curl/curl.h>
#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "order_throttle.h"
#include "broker.h"
#include "cdp_auth.h"
#include "http.h"
#include "nlohmann/json.hpp"
#include "py_fmt.h"
#include "pyobj.h"
#include "trade_settings.h"

namespace oca {
namespace trader {

using json = nlohmann::json;

// fmt_price (planner.py): the price text Coinbase gets
inline std::string cb_fmt_price(double v) {
  if(v < 1) {
    std::string s = py::f(v, 12);
    while(!s.empty() && s.back() == '0') s.pop_back();
    if(!s.empty() && s.back() == '.') s.pop_back();
    return s;
  }
  return v < 1e6 ? py::g(v, 6) : py::f(v, 2);
}

// to_coinbase (planner.py OrderIntent.to_coinbase): the create_order body
inline json to_coinbase(const Obj &intent, const std::string &product_id) {
  std::string type = intent.get("order_type")->text();
  std::string size = fmt_size(intent.get("base_size")->num());
  json cfg;
  if(type == "MARKET") cfg = {{"market_market_ioc", {{"base_size", size}}}};
  else if(type == "BRACKET")
    cfg = {{"trigger_bracket_gtc", {{"base_size", size}, {"limit_price", cb_fmt_price(intent.get("limit_price")->num())},
                                    {"stop_trigger_price", cb_fmt_price(intent.get("stop_price")->num())}}}};
  else cfg = {{"limit_limit_gtc", {{"base_size", size}, {"limit_price", cb_fmt_price(intent.get("limit_price")->num())}, {"post_only", false}}}};
  return {{"client_order_id", intent.get("client_order_id")->text()}, {"product_id", product_id}, {"side", intent.get("side")->text()},
          {"order_configuration", cfg}};
}

inline double cb_num(const json &v) {
  if(v.is_number()) return v.get<double>();
  if(v.is_string()) { try { return std::stod(v.get<std::string>()); } catch(...) {} }
  return 0.0;
}
inline double cb_snap(double value, double tick, bool down) {
  if(!(tick > 0)) return value;
  double n = value / tick;
  n = down ? std::floor(n + 1e-9) : std::ceil(n - 1e-9);
  return py::round(n * tick, 12);
}

// What the trader's own ledgers hold in each coin (bought - sold): positions() never counts more than this.
using OwnCoins = std::function<std::map<std::string, double>()>;

class CoinbaseBroker : public Broker {
public:
  struct Reply { long status = 0; std::string body, kind; };
  using Transport = std::function<Reply(const std::string &method, const std::string &path, const std::string &query, const std::string &body)>;

  static constexpr const char *HOST = "api.coinbase.com";
  cdp::Key key;
  TradeSettings settings;
  std::string quote, orders_file;
  bool preview = false;
  OwnCoins own;
  Transport transport;                        // tests: a fake Coinbase; empty: the real one (libcurl + JWT)
  json permissions;
  std::map<std::string, double> last;
  std::map<std::string, json> products;
  json ids = json::object();                  // client_order_id -> {order_id, product_id, preview?}
  long timeout_s = 20;

  CoinbaseBroker(const cdp::Key &k, const TradeSettings &s, const std::string &mode_dir, OwnCoins own_coins, bool preview_only = false,
                 Transport t = nullptr)
      : key(k), settings(s), orders_file(mode_dir + "/orders.json"), preview(preview_only), own(std::move(own_coins)), transport(std::move(t)) {
    quote = s.live_quote;
    for(auto &c : quote) c = (char)toupper((unsigned char)c);
    if(quote != "USD" && quote != "USDC") throw TradeConfigError("live_quote must be USD or USDC, not '" + s.live_quote + "'");
    try { std::ifstream in(orders_file); if(in) ids = json::parse(in); } catch(...) { ids = json::object(); }
    if(!ids.is_object()) ids = json::object();
    permissions = call("GET", "key_permissions", "", "", "read the key permissions");
    if(permissions.value("can_transfer", false))
      throw TradeConfigError("the Coinbase trade key has Transfer permission: refused. Make a key with View + Trade only (never Transfer)");
    if(!preview && !permissions.value("can_trade", false)) throw TradeConfigError("the Coinbase trade key has no Trade permission");
  }

  // ---- the transport ----
  static size_t sink(char *p, size_t s, size_t n, void *u) { ((std::string *)u)->append(p, s * n); return s * n; }
  Reply send(const std::string &method, const std::string &path, const std::string &query, const std::string &body) {
    if(transport) return transport(method, path, query, body);
    std::string full = "/api/v3/brokerage/" + path, url = std::string("https://") + HOST + full + (query.empty() ? "" : "?" + query);
    Reply r;
    CURL *c = curl_easy_init();
    if(!c) { r.kind = "network"; return r; }
    struct curl_slist *hl = nullptr;
    std::string auth = "Authorization: Bearer " + cdp::build_jwt(key, method + " " + HOST + full);
    hl = curl_slist_append(hl, auth.c_str());
    hl = curl_slist_append(hl, "Content-Type: application/json");
    hl = curl_slist_append(hl, "Accept: application/json");
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, hl);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, timeout_s);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    if(method == "POST") { curl_easy_setopt(c, CURLOPT_POST, 1L); curl_easy_setopt(c, CURLOPT_POSTFIELDS, body.c_str()); }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, sink);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &r.body);
    CURLcode rc = curl_easy_perform(c);
    if(rc == CURLE_OK) curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &r.status);
    else r.kind = rc == CURLE_OPERATION_TIMEDOUT ? "timeout" : "network";
    curl_slist_free_all(hl);
    curl_easy_cleanup(c);
    return r;
  }
  // one request; a failure is a BrokerError of the right class (no key material in any message)
  json call(const std::string &method, const std::string &path, const std::string &query, const std::string &body, const std::string &what) {
    Reply r = send(method, path, query, body);
    if(!r.kind.empty()) throw BrokerError("Coinbase: " + what + " failed (" + r.kind + ")", Obj::none(), r.kind, "infra");
    json j;
    try { j = json::parse(r.body.empty() ? "{}" : r.body); } catch(...) { j = json::object(); }
    if(r.status >= 200 && r.status < 300) return j;
    std::string msg;
    for(const char *k : {"message", "error_details", "error"}) if(j.is_object() && j.contains(k) && j[k].is_string()) { msg = j[k]; break; }
    if(msg.size() > 200) msg = msg.substr(0, 200);
    std::string cls = r.status == 429 ? "rate" : (r.status == 401 || r.status == 403) ? "auth" : r.status >= 500 ? "infra" : "reject";
    BrokerError e("Coinbase: " + what + " failed (HTTP " + std::to_string(r.status) + (msg.empty() ? "" : ": " + msg) + ")",
                  Obj::integer(r.status), j.is_object() ? j.value("error", std::string("HTTP_" + std::to_string(r.status))) : "", cls);
    e.auth_failure = cls == "auth";
    throw e;
  }
  // orders.json written whole (temp + fdatasync + rename): a failed write never replaces the good file, and is an
  // error (the Coinbase order ids are what cancel and read need; review 11/21 S6)
  void save_ids() {
    std::error_code dec;
    std::filesystem::create_directories(std::filesystem::path(orders_file).parent_path(), dec);
    std::string tmp = orders_file + "." + std::to_string(getpid()) + ".tmp", text = ids.dump(1);
    int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
    bool ok = fd >= 0;
    size_t off = 0;
    while(ok && off < text.size()) {
      ssize_t n = ::write(fd, text.data() + off, text.size() - off);
      if(n <= 0) ok = false; else off += (size_t)n;
    }
    if(ok && ::fdatasync(fd) != 0) ok = false;
    if(fd >= 0 && ::close(fd) != 0) ok = false;
    std::error_code ec;
    if(ok) { std::filesystem::rename(tmp, orders_file, ec); ok = !ec; }
    if(!ok) {
      std::filesystem::remove(tmp, ec);
      throw BrokerError("Coinbase: cannot write " + orders_file + " (the order ids): " + std::strerror(errno), Obj::none(), "LOCAL_WRITE", "infra");
    }
  }

  // ---- account ----
  std::string account_id() const override {
    std::string uuid = permissions.value("portfolio_uuid", std::string("?"));
    std::string type = permissions.value("portfolio_type", std::string(""));
    return "Coinbase portfolio " + uuid.substr(0, 8) + " (" + (type.empty() ? "default" : type) + ", live" + (preview ? " preview" : "") +
           ", buys with " + quote + ")";
  }
  std::map<std::string, std::pair<double, double>> balances() {      // currency -> (available, hold)
    std::map<std::string, std::pair<double, double>> out;
    std::string cursor;
    for(int i = 0; i < 20; i++) {
      json page = call("GET", "accounts", "limit=250" + (cursor.empty() ? std::string() : "&cursor=" + http::quote_plus(cursor)), "", "list the accounts");
      if(page.contains("accounts") && page["accounts"].is_array())
        for(auto &a : page["accounts"]) {
          std::string cur = a.value("currency", "");
          for(auto &ch : cur) ch = (char)toupper((unsigned char)ch);
          double av = a.contains("available_balance") ? cb_num(a["available_balance"].value("value", json("0"))) : 0.0;
          double hd = a.contains("hold") ? cb_num(a["hold"].value("value", json("0"))) : 0.0;
          out[cur].first += av; out[cur].second += hd;
        }
      cursor = page.value("cursor", std::string(""));
      if(!page.value("has_next", false) || cursor.empty()) break;
    }
    return out;
  }
  double cash() override { auto b = balances(); return py::round(b.count(quote) ? b[quote].first : 0.0, 2); }
  Obj total_cash_obj() override { auto b = balances(); return Obj::number(py::round(b.count(quote) ? b[quote].first + b[quote].second : 0.0, 2)); }
  // the coins the trader holds: what the account has, but never more than its own ledgers bought
  std::map<std::string, double> positions() override {
    std::map<std::string, double> mine = own ? own() : std::map<std::string, double>(), out;
    if(mine.empty()) return out;
    auto b = balances();
    for(auto &kv : mine) {
      std::string cur = kv.first.substr(0, kv.first.find('-'));
      double have = b.count(cur) ? b[cur].first + b[cur].second : 0.0;
      double q = std::min(have, kv.second);
      if(q > 0) out[kv.first] = q;
    }
    return out;
  }
  std::string coinbase_id(const std::string &product) const { return product.substr(0, product.find('-')) + "-" + quote; }
  void update(const std::vector<std::pair<std::string, Bars>> &bars) override {
    for(auto &pb : bars) if(pb.second.size()) last[pb.first] = pb.second.close.back();
  }

  // ---- product rules ----
  const json &product(const std::string &p) {
    auto it = products.find(p);
    if(it != products.end()) return it->second;
    return products[p] = call("GET", "products/" + coinbase_id(p), "", "", "read " + coinbase_id(p));
  }
  std::string product_problem(const std::string &p) override {
    const json &j = product(p);
    const std::pair<const char *, const char *> flags[] = {{"trading_disabled", "trading disabled"}, {"is_disabled", "disabled"}, {"cancel_only", "cancel only"},
                                                           {"limit_only", "limit only"}, {"post_only", "post only"}, {"view_only", "view only"}};
    for(auto &f : flags) if(j.value(f.first, false)) return "Coinbase: " + p + " is " + f.second;
    std::string st = j.value("status", std::string("online"));
    for(auto &c : st) c = (char)tolower((unsigned char)c);
    if(st != "online") return "Coinbase: " + p + " status " + st;
    return "";
  }
  double size_step_of(const std::string &p, std::optional<double>) override {
    double s = cb_num(product(p).value("base_increment", json("0")));
    return s > 0 ? s : 1e-8;
  }
  double round_price(const std::string &p, double price, const std::string &kind) override {
    return cb_snap(price, cb_num(product(p).value("quote_increment", json("0"))), kind != "sell");
  }
  OrderIntent normalize(const OrderIntent &in) override {
    OrderIntent o = in;
    o.base_size = cb_snap(in.base_size, size_step_of(in.product, std::nullopt), true);
    if(in.limit_price) o.limit_price = round_price(in.product, *in.limit_price, in.side == "BUY" ? "buy" : "sell");
    if(in.stop_price) o.stop_price = round_price(in.product, *in.stop_price, "stop");
    return o;
  }

  // ---- orders ----
  Obj place(const Obj &intent) override {
    std::string cid = intent.get("client_order_id")->text(), p = intent.get("product")->text(), side = intent.get("side")->text();
    // the trader never sells a coin beyond what its own ledgers bought (the owner's own coins are never sold)
    if(side == "SELL") {
      auto mine = own ? own() : std::map<std::string, double>();
      double held = mine.count(p) ? mine[p] : 0.0, size = intent.get("base_size")->num();
      if(size > held * (1 + 1e-9) + 1e-12)
        throw BrokerError(cid + ": refused: selling " + py::g(size, 8) + " " + p + " but the trader bought only " + py::g(held, 8) +
                          " (never sells coins it did not buy)", Obj::none(), "NOT_OWN_COINS", "reject");
    }
    const json &rules = product(p);
    double size = intent.get("base_size")->num();
    if(side == "BUY") {      // the hard cap per order (live_max_order_dollars), whatever the other limits say
      const Obj *lpp = intent.get("limit_price");
      double px = lpp && !lpp->is_none() ? lpp->num() : (last.count(p) ? last[p] : 0.0);
      if(px <= 0)          // a market buy with no last price yet: the cap cannot be checked, so it is not sent
        throw BrokerError(cid + ": refused: no price to check live_max_order_dollars for " + p, Obj::none(), "OVER_ORDER_CAP", "reject");
      if(size * px > settings.live_order_cap() + 1e-9)       // live_max_order_dollars, never over live_max_position_dollars
        throw BrokerError(cid + ": refused: " + py::f(size * px, 2) + " " + quote + " is over the per-order cap " + py::f(settings.live_order_cap(), 2) +
                          " (live_max_order_dollars, at most live_max_position_dollars)",
                          Obj::none(), "OVER_ORDER_CAP", "reject");
    }
    if(size < cb_num(rules.value("base_min_size", json("0"))))
      throw BrokerError(cid + ": " + py::g(size, 8) + " is under the minimum size", Obj::none(), "UNDER_MIN_SIZE", "reject");
    const Obj *lp = intent.get("limit_price");
    double price = lp && !lp->is_none() ? lp->num() : (last.count(p) ? last[p] : 0.0);
    if(price > 0 && size * price < cb_num(rules.value("quote_min_size", json("0"))))
      throw BrokerError(cid + ": " + py::f(size * price, 2) + " " + quote + " is under the minimum order value", Obj::none(), "UNDER_MIN_VALUE", "reject");
    json body = to_coinbase(intent, coinbase_id(p));
    if(preview) {
      json pv = body;
      pv.erase("client_order_id");
      json res = call("POST", "orders/preview", "", pv.dump(), "preview " + cid);
      std::vector<std::string> errs;
      if(res.contains("errs") && res["errs"].is_array()) for(auto &e : res["errs"]) errs.push_back(e.is_string() ? e.get<std::string>() : e.dump());
      if(!errs.empty()) {
        std::string m;
        for(auto &e : errs) m += (m.empty() ? "" : ", ") + e;
        throw BrokerError("Coinbase preview refused " + cid + ": " + m, Obj::none(), errs[0], "reject");
      }
      ids[cid] = {{"order_id", "preview-" + cid}, {"product_id", coinbase_id(p)}, {"preview", res}};
      save_ids();
      Obj out = Obj::new_dict();
      out.set("order_id", Obj::str("preview-" + cid));
      return out;
    }
    // the per-minute throttle (order_throttle.h): every real order, closes too
    std::string thr = order_throttle_take(fs::path(orders_file).parent_path().string(), settings.live_max_orders_per_minute,
                                          (int64_t)time(nullptr));
    if(thr.rfind("cannot ", 0) == 0) throw BrokerError("Coinbase: " + thr, Obj::none(), "LOCAL_WRITE", "infra");
    if(!thr.empty()) throw BrokerError(cid + ": refused: " + thr, Obj::none(), "THROTTLED", "reject");
    json res = call("POST", "orders", "", body.dump(), "place " + cid);
    if(!res.value("success", false)) {
      json err = res.contains("error_response") ? res["error_response"] : json::object();
      std::string reason;
      for(const char *k : {"preview_failure_reason", "new_order_failure_reason", "error"})
        if(err.contains(k) && err[k].is_string() && !err[k].get<std::string>().empty()) { reason = err[k]; break; }
      if(reason.empty()) reason = res.value("failure_reason", std::string("unknown"));
      std::string msg = err.value("message", std::string(""));
      throw BrokerError("Coinbase refused " + cid + ": " + reason + (msg.empty() ? "" : " " + msg), Obj::none(), reason, "reject");
    }
    std::string oid = res.contains("success_response") ? res["success_response"].value("order_id", std::string("")) : "";
    if(oid.empty()) oid = res.value("order_id", std::string(""));
    ids[cid] = {{"order_id", oid}, {"product_id", coinbase_id(p)}};
    save_ids();
    Obj out = Obj::new_dict();
    out.set("order_id", Obj::str(oid));
    return out;
  }

  bool order(const std::string &cid, Obj &out) override {
    if(!ids.contains(cid)) return false;
    std::string oid = ids[cid].value("order_id", std::string(""));
    out = Obj::new_dict();
    if(oid.rfind("preview-", 0) == 0 || oid.empty()) {      // previewed: nothing was placed
      out.set("status", Obj::str("CANCELLED")); out.set("filled_qty", Obj::number(0.0)); out.set("filled_price", Obj::none()); out.set("fee", Obj::number(0.0));
      return true;
    }
    json j = call("GET", "orders/historical/" + oid, "", "", "read " + cid);
    out = status_of(j.contains("order") ? j["order"] : json::object());
    return true;
  }

  // one Coinbase order record -> {status, filled_qty, filled_price, fee}
  static Obj status_of(const json &o) {
    Obj out = Obj::new_dict();
    std::string st = o.value("status", std::string("OPEN"));
    for(auto &c : st) c = (char)toupper((unsigned char)c);
    if(st == "CANCEL_QUEUED" || st == "EDIT_QUEUED" || st == "UNKNOWN_ORDER_STATUS" || st == "PENDING" || st == "QUEUED") st = "OPEN";
    double filled = o.contains("filled_size") ? cb_num(o["filled_size"]) : 0.0;
    out.set("status", Obj::str(st)); out.set("filled_qty", Obj::number(filled));
    out.set("filled_price", filled > 0 && o.contains("average_filled_price") ? Obj::number(cb_num(o["average_filled_price"])) : Obj::none());
    out.set("fee", Obj::number(o.contains("total_fees") ? cb_num(o["total_fees"]) : 0.0));
    return out;
  }

  // a real POST /orders that failed on a timeout / network / 5xx may have made the order (review 11/21 S3)
  bool place_may_survive_errors() const override { return !preview; }
  double cycle_price(const std::string &p) override { auto it = last.find(p); return it == last.end() ? 0.0 : it->second; }

  // after a place_unknown: the order of client id cid, looked up in the product's orders when orders.json does not
  // have it (GET orders/historical/batch, newest first, at most 5 pages); a found order is added to orders.json
  bool find_order(const std::string &cid, const std::string &product, Obj &out) override {
    if(ids.contains(cid)) return order(cid, out);
    if(preview) return false;
    std::string cursor;
    for(int page = 0; page < 5; page++) {
      std::string q = "product_ids=" + http::quote_plus(coinbase_id(product)) + "&limit=100" +
                      (cursor.empty() ? std::string() : "&cursor=" + http::quote_plus(cursor));
      json j = call("GET", "orders/historical/batch", q, "", "list the " + coinbase_id(product) + " orders");
      if(j.contains("orders") && j["orders"].is_array())
        for(auto &o : j["orders"])
          if(o.is_object() && o.value("client_order_id", std::string()) == cid) {
            ids[cid] = {{"order_id", o.value("order_id", std::string())}, {"product_id", coinbase_id(product)}, {"adopted", true}};
            save_ids();
            out = status_of(o);
            out.set("order_id", Obj::str(o.value("order_id", std::string())));
            return true;
          }
      cursor = j.value("cursor", std::string(""));
      if(!j.value("has_next", false) || cursor.empty()) break;
    }
    return false;
  }

  void cancel(const std::string &cid) override {
    if(!ids.contains(cid)) throw BrokerError(cid + ": no Coinbase order id to cancel", Obj::none(), "NOT_FOUND", "reject");
    std::string oid = ids[cid].value("order_id", std::string(""));
    if(oid.rfind("preview-", 0) == 0) return;
    json res = call("POST", "orders/batch_cancel", "", json({{"order_ids", {oid}}}).dump(), "cancel " + cid);
    json r0 = res.contains("results") && res["results"].is_array() && !res["results"].empty() ? res["results"][0] : json::object();
    if(r0.value("success", false)) return;
    Obj d;
    if(order(cid, d)) {          // already filled or cancelled is not an error
      std::string st = d.get("status")->text();
      if(st == "FILLED" || st == "CANCELLED" || st == "EXPIRED" || st == "FAILED") return;
    }
    throw BrokerError("Coinbase did not cancel " + cid + ": " + r0.value("failure_reason", std::string("unknown")), Obj::none(),
                      r0.value("failure_reason", std::string("unknown")), "infra");
  }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_COINBASE_BROKER_H__
