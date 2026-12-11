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
// providers.h: the market data providers and their registry (oca_public python/oca_apis/providers/, the same
// records, field for field and in the same order, so the files both sides write are byte-equal):
//
//   Coinbase   Advanced Trade public market data (no key): products, candles (350 a request), book, ticker
//   Kraken     the keyless backup: candles (720 latest bars; 2 h / 6 h built from 1 h), book, ticker
//   CoinGecko  market cap, supply, ATH (markets) and the products backup; optional demo key in a header
//   MarketData the fallback order per kind of data, from the settings key data_api
//
// Every record says which provider answered (source); last_sources keeps the failures before it. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PROVIDERS_H__
#define __OCA_PROVIDERS_H__

#include <algorithm>
#include <cmath>
#include <ctime>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "http.h"
#include "nlohmann/json.hpp"
#include "py_json.h"
#include "records.h"

namespace oca {
namespace providers {

using json = nlohmann::ordered_json;   // the vendor's key order kept (Python dicts keep it)
using py::Row;
using py::Value;

struct ProviderError : std::runtime_error {
  explicit ProviderError(const std::string &m) : std::runtime_error(m) {}
};
struct NotProvided : ProviderError {
  explicit NotProvided(const std::string &m) : ProviderError(m) {}
};

// The transport: url + params + headers -> JSON (tests give a fake)
using Get = std::function<json(const std::string &, const http::Params &, const http::Headers &)>;

inline Get real_get(http::RateBudget *rate) {
  return [rate](const std::string &url, const http::Params &p, const http::Headers &h) {
    return json::parse(http::get_body(url, p, h, rate));   // ordered: the vendor's key order, as Python reads it
  };
}

// ---- Python's view of a JSON value ----
inline double jnum(const json *v) {           // records.num(x): float(x), None / junk -> NaN
  if(!v || v->is_null()) return records::nan();
  if(v->is_boolean()) return v->get<bool>() ? 1.0 : 0.0;
  if(v->is_number()) return v->get<double>();
  if(v->is_string()) return py::num(v->get<std::string>());
  return records::nan();
}
inline const json *at(const json &o, const char *k) {
  if(!o.is_object()) return nullptr;
  auto it = o.find(k);
  return it == o.end() ? nullptr : &*it;
}
inline bool truthy(const json *v) {           // Python's bool(x)
  if(!v || v->is_null()) return false;
  if(v->is_boolean()) return v->get<bool>();
  if(v->is_number_integer()) return v->get<long long>() != 0;
  if(v->is_number()) return v->get<double>() != 0;
  if(v->is_string()) return !v->get<std::string>().empty();
  if(v->is_array() || v->is_object()) return !v->empty();
  return false;
}
inline Value jval(const json *v) {            // the value itself, as Python would write it back
  if(!v || v->is_null()) return Value::null();
  if(v->is_boolean()) return Value::boolean(v->get<bool>());
  if(v->is_number_integer()) return Value::integer(v->get<long long>());
  if(v->is_number()) return Value::number(v->get<double>());
  if(v->is_string()) return Value::str(v->get<std::string>());
  return Value::str(v->dump());
}
inline Value or_val(const json *a, const json *b) { return truthy(a) ? jval(a) : jval(b); }   // a or b
inline std::string jstr(const json *v) { return v && v->is_string() ? v->get<std::string>() : ""; }

inline int64_t now_s() { return (int64_t)time(nullptr); }

// Sort by -(x if x is not NaN else -1), stable (rows.sort(key=...))
inline void sort_desc_nan_last(std::vector<Row> &rows, const std::string &key) {
  std::stable_sort(rows.begin(), rows.end(), [&](const Row &a, const Row &b) {
    double x = a.f(key), y = b.f(key);
    double kx = -(std::isnan(x) ? -1 : x), ky = -(std::isnan(y) ? -1 : y);
    return kx < ky;
  });
}

class Provider {
public:
  std::string name = "base";
  std::function<int64_t()> now = now_s;
  virtual ~Provider() {}
  virtual std::vector<Row> products(const std::string &quote = "USD") { (void)quote; throw NotProvided(name + ": products"); }
  virtual std::vector<Row> candles(const std::string &pid, const std::string &gran, int64_t start, int64_t end) {
    (void)pid; (void)gran; (void)start; (void)end;
    throw NotProvided(name + ": candles");
  }
  virtual Row book(const std::string &pid, int limit = 250) { (void)pid; (void)limit; throw NotProvided(name + ": book"); }
  virtual std::vector<Row> ticker(const std::vector<std::string> &pids) { (void)pids; throw NotProvided(name + ": ticker"); }
};

inline std::string upper(std::string s) { for(auto &c : s) c = (char)toupper((unsigned char)c); return s; }

// ----------------------------------------------------------- //
class Coinbase : public Provider {
public:
  static constexpr const char *BASE_URL = "https://api.coinbase.com/api/v3/brokerage/market";
  static const int MAX_CANDLES = 350;
  Get get;
  explicit Coinbase(Get g = nullptr) { name = "coinbase"; get = g ? g : real_get(http::budget("api.coinbase.com", 8)); }

  json call(const std::string &path, const http::Params &p = {}) { return get(std::string(BASE_URL) + path, p, {}); }

  std::vector<Row> products(const std::string &quote = "USD") override {
    json data = call("/products", {{"product_type", "SPOT"}, {"get_all_products", "true"}});
    std::string stamp = records::utc_iso(now());
    std::vector<Row> rows;
    const json *ps = at(data, "products");
    if(ps && ps->is_array())
      for(auto &p : *ps) {
        if(!quote.empty() && upper(jstr(at(p, "quote_currency_id"))) != upper(quote)) continue;
        double price = jnum(at(p, "price")), volume = jnum(at(p, "volume_24h"));
        double qv = jnum(at(p, "approximate_quote_24h_volume"));
        if(std::isnan(qv)) qv = price * volume;
        Row r;
        r["product_id"] = jval(at(p, "product_id"));
        r["symbol"] = or_val(at(p, "base_display_symbol"), at(p, "base_currency_id"));
        r["name"] = at(p, "base_name") ? jval(at(p, "base_name")) : Value::str("");
        r["quote"] = jval(at(p, "quote_currency_id"));
        r["price"] = Value::number(price);
        r["change_24h_pct"] = Value::number(jnum(at(p, "price_percentage_change_24h")));
        r["volume_24h"] = Value::number(volume);
        r["quote_volume_24h"] = Value::number(qv);
        r["volume_change_24h_pct"] = Value::number(jnum(at(p, "volume_percentage_change_24h")));
        r["status"] = at(p, "status") ? jval(at(p, "status")) : Value::str("");
        r["trading_disabled"] = Value::boolean(truthy(at(p, "trading_disabled")) || truthy(at(p, "is_disabled")));
        r["cancel_only"] = Value::boolean(truthy(at(p, "cancel_only")));
        r["limit_only"] = Value::boolean(truthy(at(p, "limit_only")));
        r["post_only"] = Value::boolean(truthy(at(p, "post_only")));
        r["new"] = Value::boolean(truthy(at(p, "new")));
        r["base_increment"] = Value::number(jnum(at(p, "base_increment")));
        r["quote_increment"] = Value::number(jnum(at(p, "quote_increment")));
        r["base_min_size"] = Value::number(jnum(at(p, "base_min_size")));
        r["source"] = Value::str(name);
        r["timestamp_utc"] = Value::str(stamp);
        rows.push_back(py::ordered(r, records::PRODUCT()));
      }
    sort_desc_nan_last(rows, "quote_volume_24h");
    return rows;
  }

  std::vector<Row> candles(const std::string &pid, const std::string &granularity, int64_t start, int64_t end) override {
    std::string g = upper(granularity);
    auto gs = records::GRANULARITY_SECONDS().find(g);
    if(gs == records::GRANULARITY_SECONDS().end()) throw ProviderError("coinbase: no " + g + " candles");
    int64_t step = gs->second, t0 = start, t1 = end;
    std::map<int64_t, Row> bars;
    while(t0 < t1) {
      int64_t t_end = std::min(t0 + step * MAX_CANDLES, t1);
      json data = call("/products/" + pid + "/candles", {{"start", std::to_string(t0)}, {"end", std::to_string(t_end)},
                                                         {"granularity", g}, {"limit", std::to_string(MAX_CANDLES)}});
      const json *cs = at(data, "candles");
      if(cs && cs->is_array())
        for(auto &c : *cs) {
          const json *sv = at(c, "start");
          int64_t s = sv && sv->is_string() ? std::stoll(sv->get<std::string>()) : sv && sv->is_number() ? sv->get<int64_t>() : 0;
          if(start <= s && s < t1) {
            Row r;
            r["product_id"] = Value::str(pid); r["start"] = Value::str(records::utc_iso(s));
            r["open"] = Value::number(jnum(at(c, "open"))); r["high"] = Value::number(jnum(at(c, "high")));
            r["low"] = Value::number(jnum(at(c, "low"))); r["close"] = Value::number(jnum(at(c, "close")));
            r["volume"] = Value::number(jnum(at(c, "volume"))); r["source"] = Value::str(name);
            bars[s] = py::ordered(r, records::CANDLE());
          }
        }
      t0 = t_end;
    }
    std::vector<Row> out;
    for(auto &b : bars) out.push_back(b.second);
    return out;
  }

  // The order book's levels too (the traders and the virtual broker use them, not only the summary)
  Row book_levels(const std::string &pid, int limit, std::vector<std::pair<double, double>> &bids,
                  std::vector<std::pair<double, double>> &asks) {
    json data = call("/product_book", {{"product_id", pid}, {"limit", std::to_string(limit)}});
    const json *pb = at(data, "pricebook");
    json empty = json::object();
    const json &book = pb ? *pb : empty;
    auto levels = [&](const char *side, std::vector<std::pair<double, double>> &out) {
      out.clear();
      const json *l = at(book, side);
      if(l && l->is_array())
        for(auto &x : *l) {
          double p = jnum(at(x, "price")), s = jnum(at(x, "size"));
          if(!std::isnan(p) && !std::isnan(s)) out.push_back({p, s});
        }
    };
    levels("bids", bids);
    levels("asks", asks);
    Row m = records::book_metrics(bids, asks);
    m["product_id"] = Value::str(pid);
    m["time"] = truthy(at(book, "time")) ? jval(at(book, "time")) : Value::str(records::utc_iso(now()));
    m["source"] = Value::str(name);
    return py::ordered(m, records::BOOK());
  }

  Row book(const std::string &pid, int limit = 250) override {
    std::vector<std::pair<double, double>> b, a;
    return book_levels(pid, limit, b, a);
  }

  // the last `limit` public trades of a product (the ticker's trades: trade_id, price, size, side, time), as sent
  json trades(const std::string &pid, int limit = 100) {
    json data = call("/products/" + pid + "/ticker", {{"limit", std::to_string(limit)}});
    const json *tr = at(data, "trades");
    return tr && tr->is_array() ? *tr : json::array();
  }

  std::vector<Row> ticker(const std::vector<std::string> &pids) override {
    std::vector<Row> rows;
    std::string stamp = records::utc_iso(now());
    for(auto &pid : pids) {
      json data = call("/products/" + pid + "/ticker", {{"limit", "1"}});
      const json *tr = at(data, "trades");
      Row r;
      r["product_id"] = Value::str(pid);
      r["price"] = Value::number(tr && tr->is_array() && !tr->empty() ? jnum(at((*tr)[0], "price")) : records::nan());
      r["best_bid"] = Value::number(jnum(at(data, "best_bid")));
      r["best_ask"] = Value::number(jnum(at(data, "best_ask")));
      r["volume_24h"] = Value::number(records::nan());
      r["source"] = Value::str(name);
      r["timestamp_utc"] = Value::str(stamp);
      rows.push_back(py::ordered(r, records::TICKER()));
    }
    return rows;
  }
};

// ----------------------------------------------------------- //
inline std::string kraken_pair(const std::string &product_id) {    // 'BTC-USD' -> 'XBTUSD'
  std::string p = upper(product_id);
  size_t d = p.find('-');
  std::string base = p.substr(0, d), quote = d == std::string::npos ? "" : p.substr(d + 1);
  if(base == "BTC") base = "XBT";
  else if(base == "DOGE") base = "XDG";
  return base + (quote.empty() ? "USD" : quote);
}

class Kraken : public Provider {
public:
  static constexpr const char *BASE_URL = "https://api.kraken.com/0/public";
  Get get;
  explicit Kraken(Get g = nullptr) { name = "kraken"; get = g ? g : real_get(http::budget("api.kraken.com", 1)); }

  json call(const std::string &path, const http::Params &p) {
    json data = get(std::string(BASE_URL) + path, p, {});
    const json *err = at(data, "error");
    if(truthy(err)) {
      std::string m;
      for(auto &e : *err) m += (m.empty() ? "" : "; ") + (e.is_string() ? e.get<std::string>() : e.dump());
      throw ProviderError("kraken: " + m);
    }
    const json *r = at(data, "result");
    return truthy(r) ? *r : json::object();
  }

  std::vector<Row> products(const std::string &) override {
    throw NotProvided("kraken: products (CoinGecko is the products backup)");
  }

  std::vector<Row> candles(const std::string &pid, const std::string &granularity, int64_t start, int64_t end) override {
    std::string g = upper(granularity);
    if(g == "TWO_HOUR" || g == "SIX_HOUR") return join_hours(candles(pid, "ONE_HOUR", start, end), g == "TWO_HOUR" ? 2 : 6, pid);
    static const std::map<std::string, int> minutes = {{"ONE_MINUTE", 1}, {"FIVE_MINUTE", 5}, {"FIFTEEN_MINUTE", 15},
                                                      {"THIRTY_MINUTE", 30}, {"ONE_HOUR", 60}, {"ONE_DAY", 1440}};
    auto it = minutes.find(g);
    if(it == minutes.end()) throw ProviderError("kraken: no " + g + " candles");
    json res = call("/OHLC", {{"pair", kraken_pair(pid)}, {"interval", std::to_string(it->second)},
                              {"since", std::to_string(start - 1)}});
    const json *bars = nullptr;
    for(auto i = res.begin(); i != res.end(); ++i) if(i.key() != "last") { bars = &i.value(); break; }
    std::map<int64_t, Row> out;
    if(bars && bars->is_array())
      for(auto &b : *bars) {
        int64_t s = b[0].is_number() ? b[0].get<int64_t>() : std::stoll(b[0].get<std::string>());
        if(start <= s && s < end) {
          auto f = [&](int k) { return jnum(&b[k]); };
          Row r;
          r["product_id"] = Value::str(pid); r["start"] = Value::str(records::utc_iso(s));
          r["open"] = Value::number(f(1)); r["high"] = Value::number(f(2)); r["low"] = Value::number(f(3));
          r["close"] = Value::number(f(4)); r["volume"] = Value::number(f(6)); r["source"] = Value::str(name);
          out[s] = py::ordered(r, records::CANDLE());
        }
      }
    std::vector<Row> v;
    for(auto &x : out) v.push_back(x.second);
    return v;
  }

  // N-hour bars from 1 h bars, aligned to UTC multiples of N hours; a partial group is kept
  std::vector<Row> join_hours(const std::vector<Row> &bars, int hours, const std::string &pid) {
    std::map<int64_t, std::vector<const Row *>> groups;
    for(auto &b : bars) {
      int64_t t = records::parse_utc(b.s("start"));
      groups[t / (hours * 3600) * (hours * 3600)].push_back(&b);
    }
    std::vector<Row> out;
    for(auto &g : groups) {
      Row r;
      double hi = g.second[0]->f("high"), lo = g.second[0]->f("low");
      py::Sum vol;                         // sum(b['volume'] ...) as Python adds
      for(auto *b : g.second) {            // max() / min() keep the first of equal values, NaN as Python compares
        if(b->f("high") > hi) hi = b->f("high");
        if(b->f("low") < lo) lo = b->f("low");
        vol.add(b->f("volume"));
      }
      r["product_id"] = Value::str(pid); r["start"] = Value::str(records::utc_iso(g.first));
      r["open"] = Value::number(g.second.front()->f("open")); r["high"] = Value::number(hi); r["low"] = Value::number(lo);
      r["close"] = Value::number(g.second.back()->f("close")); r["volume"] = Value::number(vol.value());
      r["source"] = Value::str(name);
      out.push_back(py::ordered(r, records::CANDLE()));
    }
    return out;
  }

  Row book(const std::string &pid, int limit = 250) override {
    json res = call("/Depth", {{"pair", kraken_pair(pid)}, {"count", std::to_string(std::min(limit, 500))}});
    std::vector<std::pair<double, double>> bids, asks;
    if(!res.empty()) {
      const json &book = res.begin().value();
      auto lv = [&](const char *side, std::vector<std::pair<double, double>> &o) {
        const json *l = at(book, side);
        if(l && l->is_array()) for(auto &x : *l) o.push_back({jnum(&x[0]), jnum(&x[1])});
      };
      lv("bids", bids);
      lv("asks", asks);
    }
    Row m = records::book_metrics(bids, asks);
    m["product_id"] = Value::str(pid); m["time"] = Value::str(records::utc_iso(now())); m["source"] = Value::str(name);
    return py::ordered(m, records::BOOK());
  }

  std::vector<Row> ticker(const std::vector<std::string> &pids) override {
    std::vector<std::pair<std::string, std::string>> pairs;     // short pair -> product (insertion order)
    std::string joined;
    for(auto &p : pids) { pairs.push_back({kraken_pair(p), p}); joined += (joined.empty() ? "" : ",") + kraken_pair(p); }
    json res = call("/Ticker", {{"pair", joined}});
    std::string stamp = records::utc_iso(now());
    std::vector<Row> rows;
    for(auto i = res.begin(); i != res.end(); ++i) {
      std::string pid = match_pair(i.key(), pairs);
      if(pid.empty()) continue;
      const json &t = i.value();
      Row r;
      r["product_id"] = Value::str(pid); r["price"] = Value::number(jnum(&t["c"][0]));
      r["best_bid"] = Value::number(jnum(&t["b"][0])); r["best_ask"] = Value::number(jnum(&t["a"][0]));
      r["volume_24h"] = Value::number(jnum(&t["v"][1])); r["source"] = Value::str(name);
      r["timestamp_utc"] = Value::str(stamp);
      rows.push_back(py::ordered(r, records::TICKER()));
    }
    std::stable_sort(rows.begin(), rows.end(), [&](const Row &a, const Row &b) {
      return std::find(pids.begin(), pids.end(), a.s("product_id")) < std::find(pids.begin(), pids.end(), b.s("product_id"));
    });
    return rows;
  }

  static std::string match_pair(const std::string &key, const std::vector<std::pair<std::string, std::string>> &pairs) {
    for(auto &p : pairs) if(p.first == key) return p.second;
    for(auto &p : pairs) {
      std::string base = p.first.substr(0, p.first.size() - 3), quote = p.first.substr(p.first.size() - 3);
      if(key.size() >= quote.size() && key.compare(key.size() - quote.size(), quote.size(), quote) == 0 &&
         key.substr(0, key.size() - quote.size()).find(base) != std::string::npos)
        return p.second;
    }
    return "";
  }
};

// ----------------------------------------------------------- //
class CoinGecko : public Provider {
public:
  static constexpr const char *BASE_URL = "https://api.coingecko.com/api/v3";
  Get get;
  std::string key;     // the optional demo key (a header, never the URL)
  explicit CoinGecko(Get g = nullptr, const std::string &k = "") : key(k) {
    name = "coingecko";
    get = g ? g : real_get(http::budget("api.coingecko.com", 0.4, 2));
  }
  json call(const std::string &path, const http::Params &p) {
    http::Headers h;
    if(!key.empty()) h.push_back({"x-cg-demo-api-key", key});
    return get(std::string(BASE_URL) + path, p, h);
  }

  static const std::vector<std::string> &MARKET() {
    static const std::vector<std::string> v = {
        "symbol", "coingecko_id", "name", "price", "market_cap", "market_cap_rank", "fdv", "total_volume",
        "circulating_supply", "total_supply", "max_supply", "ath", "ath_change_pct", "ath_date", "atl", "change_1h_pct",
        "change_24h_pct", "change_7d_pct", "change_30d_pct", "last_updated"};
    return v;
  }

  std::vector<Row> markets(int top = 250) {
    std::vector<Row> rows;
    int page = 1, per_page = std::min(250, top);
    while((int)rows.size() < top) {
      json data = call("/coins/markets", {{"vs_currency", "usd"}, {"order", "market_cap_desc"},
                                          {"per_page", std::to_string(per_page)}, {"page", std::to_string(page)},
                                          {"price_change_percentage", "1h,24h,7d,30d"}});
      if(!truthy(&data)) break;
      for(auto &c : data) {
        Row r;
        r["symbol"] = Value::str(upper(jstr(at(c, "symbol"))));
        r["coingecko_id"] = jval(at(c, "id")); r["name"] = jval(at(c, "name"));
        r["price"] = Value::number(jnum(at(c, "current_price"))); r["market_cap"] = Value::number(jnum(at(c, "market_cap")));
        r["market_cap_rank"] = jval(at(c, "market_cap_rank"));
        r["fdv"] = Value::number(jnum(at(c, "fully_diluted_valuation")));
        r["total_volume"] = Value::number(jnum(at(c, "total_volume")));
        r["circulating_supply"] = Value::number(jnum(at(c, "circulating_supply")));
        r["total_supply"] = Value::number(jnum(at(c, "total_supply")));
        r["max_supply"] = Value::number(jnum(at(c, "max_supply"))); r["ath"] = Value::number(jnum(at(c, "ath")));
        r["ath_change_pct"] = Value::number(jnum(at(c, "ath_change_percentage"))); r["ath_date"] = jval(at(c, "ath_date"));
        r["atl"] = Value::number(jnum(at(c, "atl")));
        r["change_1h_pct"] = Value::number(jnum(at(c, "price_change_percentage_1h_in_currency")));
        const json *c24 = at(c, "price_change_percentage_24h_in_currency");
        r["change_24h_pct"] = Value::number(jnum(c24 ? c24 : at(c, "price_change_percentage_24h")));
        r["change_7d_pct"] = Value::number(jnum(at(c, "price_change_percentage_7d_in_currency")));
        r["change_30d_pct"] = Value::number(jnum(at(c, "price_change_percentage_30d_in_currency")));
        r["last_updated"] = jval(at(c, "last_updated"));
        rows.push_back(py::ordered(r, MARKET()));
      }
      if((int)data.size() < per_page) break;
      page++;
    }
    if((int)rows.size() > top) rows.resize(top);
    sort_desc_nan_last(rows, "market_cap");
    std::set<std::string> seen;
    std::vector<Row> out;
    for(auto &r : rows) if(seen.insert(r.s("symbol")).second) out.push_back(r);
    return out;
  }

  std::vector<Row> products(const std::string &quote = "USD") override {
    std::string stamp = records::utc_iso(now()), q = upper(quote);
    std::vector<Row> out;
    for(auto &m : markets()) {
      double price = m.f("price");
      Row r;
      r["product_id"] = Value::str(m.s("symbol") + "-" + q); r["symbol"] = *m.get("symbol"); r["name"] = *m.get("name");
      r["quote"] = Value::str(q); r["price"] = Value::number(price); r["change_24h_pct"] = *m.get("change_24h_pct");
      r["volume_24h"] = Value::number(price != 0 ? m.f("total_volume") / price : records::nan());   // "if price" (NaN is true)
      r["quote_volume_24h"] = *m.get("total_volume");
      r["volume_change_24h_pct"] = Value::number(records::nan()); r["status"] = Value::str("online");
      r["trading_disabled"] = Value::boolean(false); r["cancel_only"] = Value::boolean(false);
      r["limit_only"] = Value::boolean(false); r["post_only"] = Value::boolean(false); r["new"] = Value::boolean(false);
      r["base_increment"] = Value::number(records::nan()); r["quote_increment"] = Value::number(records::nan());
      r["base_min_size"] = Value::number(records::nan()); r["source"] = Value::str(name);
      r["timestamp_utc"] = Value::str(stamp);
      out.push_back(py::ordered(r, records::PRODUCT()));
    }
    sort_desc_nan_last(out, "quote_volume_24h");
    return out;
  }

  std::vector<Row> candles(const std::string &, const std::string &, int64_t, int64_t) override {
    throw NotProvided("coingecko: candles (Kraken is the candles backup)");
  }
};

// ----------------------------------------------------------- //
// The registry: the fallback order per kind of data (settings key data_api)
class MarketData {
public:
  std::map<std::string, std::vector<std::string>> order = {{"products", {"coinbase", "coingecko"}},
                                                           {"candles", {"coinbase", "kraken"}},
                                                           {"book", {"coinbase", "kraken"}},
                                                           {"ticker", {"coinbase", "kraken"}}};
  std::map<std::string, std::pair<std::string, std::vector<std::string>>> last_sources;   // kind -> (source, failed)
  std::map<std::string, std::unique_ptr<Provider>> providers;

  // settings: the parsed settings JSON (its data_api key, when there)
  explicit MarketData(const nlohmann::json &settings = nlohmann::json::object()) {
    if(settings.is_object() && settings.contains("data_api") && settings["data_api"].is_object())
      for(auto &kv : settings["data_api"].items()) {
        std::vector<std::string> names;
        for(auto &n : kv.value()) names.push_back(n.get<std::string>());
        order[kv.key()] = names;
      }
    for(auto &k : order)
      for(auto &n : k.second)
        if(n != "coinbase" && n != "kraken" && n != "coingecko") throw std::invalid_argument("data_api." + k.first + ": unknown provider " + n);
  }

  Provider &provider(const std::string &n) {
    auto &p = providers[n];
    if(!p) {
      if(n == "coinbase") p.reset(new Coinbase());
      else if(n == "kraken") p.reset(new Kraken());
      else p.reset(new CoinGecko());
    }
    return *p;
  }

  template <class F> auto call(const std::string &kind, F fn, const std::vector<std::string> &ord = {}) -> decltype(fn(*(Provider *)nullptr)) {
    std::vector<std::string> errors;
    for(auto &n : ord.empty() ? order[kind] : ord) {
      try {
        auto out = fn(provider(n));
        if(nonempty(out)) { last_sources[kind] = {n, errors}; return out; }
        errors.push_back(n + ": no data");
      } catch(const NotProvided &) {
        continue;
      } catch(const std::exception &e) {
        errors.push_back(n + ": " + e.what());
        std::cerr << kind << " from " << n << " failed: " << e.what() << "\n";
      }
    }
    std::string m;
    for(auto &e : errors) m += (m.empty() ? "" : "; ") + e;
    throw ProviderError(kind + ": every provider failed (" + (m.empty() ? std::string("none configured") : m) + ")");
  }

  std::vector<Row> products(const std::string &quote = "USD", const std::vector<std::string> &ord = {}) {
    return call("products", [&](Provider &p) { return p.products(quote); }, ord);
  }
  std::vector<Row> candles(const std::string &pid, const std::string &g, int64_t s, int64_t e, const std::vector<std::string> &ord = {}) {
    return call("candles", [&](Provider &p) { return p.candles(pid, g, s, e); }, ord);
  }
  Row book(const std::string &pid, int limit = 250, const std::vector<std::string> &ord = {}) {
    return call("book", [&](Provider &p) { return p.book(pid, limit); }, ord);
  }
  std::vector<Row> ticker(const std::vector<std::string> &pids, const std::vector<std::string> &ord = {}) {
    return call("ticker", [&](Provider &p) { return p.ticker(pids); }, ord);
  }

private:
  static bool nonempty(const std::vector<Row> &v) { return !v.empty(); }
  static bool nonempty(const Row &r) { return !r.kv.empty(); }
};

}  // namespace providers
}  // namespace oca

#endif  // __OCA_PROVIDERS_H__
