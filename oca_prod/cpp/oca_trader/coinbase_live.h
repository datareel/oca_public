// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/19/2026
// Date Last Modified: 11/19/2026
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
// coinbase_live.h: the live Coinbase Advanced Trade account, READ ONLY (owner 11/18: live stays read-only until his
// go, spot and futures separately). Only GET requests exist here: key permissions, accounts and balances, open
// orders, product facts, and the futures (CFM) balance summary and positions. There is no order, cancel, edit or
// transfer call in this file or anywhere in oca_prod; sending orders is a later code change after the owner's go.
//
// The key is the trade key (cdp_auth.h load_trade_key). A key with Transfer permission is refused, as in
// open_crypto's broker. live_quote (trade_settings.json, USD or USDC) names the cash the account buys with.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_COINBASE_LIVE_H__
#define __OCA_TRADER_COINBASE_LIVE_H__

#include <map>
#include <string>
#include <vector>

#include "cdp_auth.h"
#include "http.h"
#include "nlohmann/json.hpp"
#include "py_fmt.h"

namespace oca {
namespace trader {

struct LiveError : std::runtime_error { explicit LiveError(const std::string &m) : std::runtime_error(m) {} };

class CoinbaseLiveReader {
public:
  static constexpr const char *HOST = "api.coinbase.com";
  cdp::Key key;
  nlohmann::json permissions;
  std::string quote;
  long timeout_s = 20;
  std::function<std::string(const std::string &url, const http::Headers &h, long &status)> transport;   // tests

  CoinbaseLiveReader(const cdp::Key &k, const std::string &quote_ccy) : key(k), quote(quote_ccy) {
    std::string problem = cdp::key_problem(key);
    if(!problem.empty()) throw cdp::KeyError("the Coinbase trade key from " + key.source + " cannot sign requests: " + problem);
  }

  // one authenticated GET of /api/v3/brokerage/<path> (+ query); the JWT signs "GET host/path" without the query
  nlohmann::json get(const std::string &what, const std::string &path, const http::Params &params = {}) {
    std::string full = "/api/v3/brokerage/" + path;
    std::string url = std::string("https://") + HOST + full;
    if(!params.empty()) url += "?" + http::urlencode(params);
    http::Headers h = {{"Authorization", "Bearer " + cdp::build_jwt(key, std::string("GET ") + HOST + full)},
                       {"Content-Type", "application/json"}};
    long status = 0;
    std::string body, kind;
    if(transport) body = transport(url, h, status);
    else status = http::curl_get(url, h, timeout_s, body, kind);
    if(!kind.empty()) throw LiveError("Coinbase: " + what + " failed (" + kind + ")");
    if(status < 200 || status >= 300) {
      std::string msg;
      try {
        auto j = nlohmann::json::parse(body);
        for(const char *k : {"message", "error_details", "error"}) if(j.contains(k) && j[k].is_string()) { msg = j[k]; break; }
      } catch(...) {}
      if(msg.size() > 200) msg = msg.substr(0, 200);
      throw LiveError("Coinbase: " + what + " failed (HTTP " + std::to_string(status) + (msg.empty() ? "" : ": " + msg) + ")");
    }
    try { return nlohmann::json::parse(body); }
    catch(...) { throw LiveError("Coinbase: " + what + ": the answer is not JSON"); }
  }

  // the key's permissions; refuses a key that can move funds off Coinbase
  void open(bool require_trade = false) {
    permissions = get("read the key permissions", "key_permissions");
    if(permissions.value("can_transfer", false))
      throw cdp::KeyError("the Coinbase trade key has Transfer permission: refused. Make a key with View + Trade only");
    if(!permissions.value("can_view", false)) throw cdp::KeyError("the Coinbase trade key has no View permission");
    if(require_trade && !permissions.value("can_trade", false)) throw cdp::KeyError("the Coinbase trade key has no Trade permission");
  }

  std::string account_id() const {
    std::string uuid = permissions.value("portfolio_uuid", std::string("?"));
    std::string type = permissions.value("portfolio_type", std::string(""));
    return "Coinbase portfolio " + uuid.substr(0, 8) + " (" + (type.empty() ? "default" : type) + ", live, read-only)";
  }

  std::vector<nlohmann::json> pages(const std::string &what, const std::string &path, const char *list_key, http::Params params) {
    std::vector<nlohmann::json> out;
    std::string cursor;
    for(int page = 0; page < 50; page++) {
      http::Params p = params;
      if(!cursor.empty()) p.push_back({"cursor", cursor});
      auto j = get(what, path, p);
      if(j.contains(list_key) && j[list_key].is_array()) for(auto &x : j[list_key]) out.push_back(x);
      cursor = j.value("cursor", std::string(""));
      if(!j.value("has_next", false) || cursor.empty()) break;
    }
    return out;
  }

  static double num(const nlohmann::json &v) {
    if(v.is_number()) return v.get<double>();
    if(v.is_string()) { try { return std::stod(v.get<std::string>()); } catch(...) {} }
    return 0.0;
  }

  struct Balance { double available = 0, hold = 0; };
  std::map<std::string, Balance> balances() {      // currency -> available + on hold (in orders)
    std::map<std::string, Balance> out;
    for(auto &a : pages("list the accounts", "accounts", "accounts", {{"limit", "250"}})) {
      std::string ccy = a.value("currency", std::string(""));
      if(ccy.empty()) continue;
      Balance &b = out[ccy];
      if(a.contains("available_balance")) b.available += num(a["available_balance"].value("value", nlohmann::json("0")));
      if(a.contains("hold")) b.hold += num(a["hold"].value("value", nlohmann::json("0")));
    }
    return out;
  }

  std::vector<nlohmann::json> open_orders() {
    return pages("list the open orders", "orders/historical/batch", "orders", {{"order_status", "OPEN"}, {"limit", "250"}});
  }

  nlohmann::json product(const std::string &coinbase_id) { return get("read " + coinbase_id, "products/" + coinbase_id); }

  // futures (CFM): the balance summary and positions; an account without futures answers an error, kept as text
  nlohmann::json futures(std::string &problem) {
    nlohmann::json out = nlohmann::json::object();
    try {
      out["balance_summary"] = get("read the futures balance summary", "cfm/balance_summary").value("balance_summary", nlohmann::json::object());
      out["positions"] = get("list the futures positions", "cfm/positions").value("positions", nlohmann::json::array());
    } catch(const std::exception &e) { problem = e.what(); }
    return out;
  }
};

// the read-only check: one line about the account (check) or a JSON status (status); never prints key material
inline nlohmann::ordered_json live_status(CoinbaseLiveReader &r) {
  nlohmann::ordered_json s;
  s["account"] = r.account_id();
  s["read_only"] = true;
  s["can_view"] = r.permissions.value("can_view", false);
  s["can_trade"] = r.permissions.value("can_trade", false);
  s["can_transfer"] = r.permissions.value("can_transfer", false);
  s["key_source"] = r.key.source;
  s["quote"] = r.quote;
  auto bal = r.balances();
  nlohmann::ordered_json coins = nlohmann::ordered_json::object();
  double cash = 0, cash_hold = 0, usd = 0;
  for(auto &kv : bal) {
    if(kv.first == r.quote) { cash = kv.second.available; cash_hold = kv.second.hold; continue; }
    if(kv.first == "USD") { usd = kv.second.available; continue; }
    if(kv.second.available + kv.second.hold <= 0) continue;
    coins[kv.first] = {{"available", kv.second.available}, {"hold", kv.second.hold}};
  }
  s["cash"] = cash; s["cash_on_hold"] = cash_hold;
  if(r.quote != "USD") s["usd"] = usd;
  s["coins"] = coins;
  auto orders = r.open_orders();
  nlohmann::ordered_json ol = nlohmann::ordered_json::array();
  for(auto &o : orders)
    ol.push_back({{"product_id", o.value("product_id", "")}, {"side", o.value("side", "")}, {"status", o.value("status", "")},
                  {"client_order_id", o.value("client_order_id", "")}, {"created_time", o.value("created_time", "")}});
  s["open_orders"] = ol;
  std::string fp;
  auto fut = r.futures(fp);
  s["futures"] = fp.empty() ? nlohmann::ordered_json::parse(fut.dump()) : nlohmann::ordered_json({{"unavailable", fp}});
  return s;
}

inline std::string live_check_line(const nlohmann::ordered_json &s) {
  std::string perms = std::string(s["can_view"].get<bool>() ? "View" : "") + (s["can_trade"].get<bool>() ? " + Trade" : "") +
                      (s["can_transfer"].get<bool>() ? " + Transfer" : ", no Transfer");
  std::string fut = s["futures"].contains("unavailable") ? "futures not available (" + s["futures"]["unavailable"].get<std::string>() + ")"
                                                          : "futures: " + std::to_string(s["futures"]["positions"].size()) + " positions";
  return "live: " + s["account"].get<std::string>() + ", key " + perms + " (" + s["key_source"].get<std::string>() + "), cash " +
         py::f(s["cash"].get<double>(), 2) + " " + s["quote"].get<std::string>() + ", " + std::to_string(s["coins"].size()) + " coins held, " +
         std::to_string(s["open_orders"].size()) + " open orders, " + fut + ". No orders are sent (read-only until the owner's go).";
}

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_COINBASE_LIVE_H__
