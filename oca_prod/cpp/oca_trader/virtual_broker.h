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
// virtual_broker.h: the virtual broker (oca_public python/oca_trader/virtual.py's twin, the same account file and
// fills): a simulated Coinbase account with the realistic fill model OSA's virtual broker has, carried over to
// crypto. Fills come only from CLOSED bars that started at or after the order was placed, walked in time order,
// exits before buys; in each bar: outage (product status, a gap of virtual_gap_minutes), low volume, wide spread,
// fast market (range over virtual_fast_range_atr x the ATR of the 12 bars before, or a gap through a buy limit),
// the limit queue (a trade through by virtual_through_pct, else a touch fills with virtual_touch_fill_prob, drawn
// from sha256('order_id|bar_utc')), the volume cap (virtual_participation_pct of the bar, partials snapped down to
// base_increment), the weekend factor, slippage and fees. At placement Coinbase's own refusals (rules.h), funds,
// position, 24 h volume, and simulated API failures (virtual_api_fail_pct).
//
// The same broker serves paper mode: production feeds it the live Coinbase book (set_book) and product facts each
// cycle, so paper fills against the real book spread; its account lives in trading/coinbase/paper/. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_VIRTUAL_BROKER_H__
#define __OCA_TRADER_VIRTUAL_BROKER_H__

#include <openssl/sha.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "broker.h"
#include "ledger.h"
#include "oca_clock.h"
#include "pd.h"
#include "planner.h"
#include "py_fmt.h"
#include "pyobj.h"
#include "trade_settings.h"

namespace oca {
namespace trader {

namespace fs = std::filesystem;


// draw(*parts): a repeatable number in [0, 1) from the parts
inline double draw(const std::string &joined) {
  unsigned char h[SHA256_DIGEST_LENGTH];
  SHA256((const unsigned char *)joined.data(), joined.size(), h);
  unsigned long long v = 0;
  for(int i = 0; i < 8; i++) v = (v << 8) | h[i];
  return (double)v / 18446744073709551616.0;     // int / 2 ** 64 (true division of an int: rounded once)
}

// _snap: value on a multiple of step, down or up (a tiny tolerance keeps exact multiples)
inline double snap(double value, double step, bool down) {
  double q = value / step;
  double n = down ? std::floor(q + 1e-9) : std::ceil(q - 1e-9);
  int decimals = step < 1 ? std::max(0, -(int)std::floor(std::log10(step))) : 0;
  return py::round(n * step, decimals + 2);
}

// str(pd.Timestamp) of a naive UTC time: 2026-11-19 02:05:00
inline std::string ts_utc(int64_t t) {
  time_t x = (time_t)t;
  struct tm u;
  gmtime_r(&x, &u);
  char b[32];
  strftime(b, sizeof(b), "%Y-%m-%d %H:%M:%S", &u);
  return b;
}
inline std::string iso_utc(int64_t t) {            // datetime.isoformat() of a naive UTC time (whole seconds)
  std::string s = ts_utc(t);
  s[10] = 'T';
  return s;
}
inline int64_t parse_iso(const std::string &s) {    // naive ISO (either separator) as UTC seconds
  struct tm t = {};
  if(sscanf(s.c_str(), "%4d-%2d-%2d%*c%2d:%2d:%2d", &t.tm_year, &t.tm_mon, &t.tm_mday, &t.tm_hour, &t.tm_min, &t.tm_sec) < 6) return INT64_MIN;
  t.tm_year -= 1900; t.tm_mon -= 1;
  return (int64_t)timegm(&t);
}
inline std::string ts_et(int64_t t) {               // str() of the naive US Eastern bar time
  clock::Local l = clock::to_et(t);
  char b[32];
  snprintf(b, sizeof(b), "%04d-%02u-%02u %02d:%02d:%02d", l.year, l.month, l.day, l.hour, l.minute, l.second);
  return b;
}

// rules.check_product_rules: Coinbase's refusals for a product ('' = fine; else (message, code))
inline bool multiple_of(double value, const Obj *stepo) {
  if(!stepo) return true;
  double step = stepo->num();
  if(!stepo->truthy() || step != step || step <= 0) return true;
  double q = value / step;
  return std::fabs(q - std::nearbyint(q)) <= 1e-9 * std::max(1.0, std::fabs(q));
}
inline std::string cfmt(const char *f, double v) { char b[64]; snprintf(b, sizeof(b), f, v); return b; }

inline bool check_product_rules(const Obj &order, const Obj &product, opt last, double max_through_pct, std::string &msg, std::string &code) {
  std::string cid = order.get("client_order_id")->pystr(), pid = order.get("product_id")->pystr();
  auto bad = [&](const std::string &why, const char *c) { msg = "order " + cid + " " + pid + ": " + why; code = c; return false; };
  const Obj *st = product.get("status");
  bool status_ok = !st || st->is_none() || (st->kind == Obj::STR && (st->s.empty() || st->s == "online"));
  const Obj *td = product.get("trading_disabled");
  if((td && td->truthy()) || !status_ok) return bad("product not tradable now", "PRODUCT_TRADING_DISABLED");
  const Obj *co = product.get("cancel_only"), *lo = product.get("limit_only"), *po = product.get("post_only");
  if(co && co->truthy()) return bad("product is cancel-only", "CANCEL_ONLY");
  if(lo && lo->truthy() && order.get("kind")->text() == "MARKET") return bad("product is limit-only", "LIMIT_ONLY");
  const Obj *opo = order.get("post_only");
  if(po && po->truthy() && !(opo && opo->truthy())) return bad("product is post-only", "POST_ONLY_MODE");
  const Obj *sz = order.get("size");
  if(sz && !sz->is_none()) {
    double size = sz->num();
    const Obj *mn = product.get("base_min_size");
    if(mn && mn->num() == mn->num() && mn->truthy() && size < mn->num())
      return bad("size " + cfmt("%g", size) + " under the minimum " + cfmt("%g", mn->num()), "BELOW_MIN_SIZE");
    if(!multiple_of(size, product.get("base_increment")))
      return bad("size " + cfmt("%g", size) + " not a multiple of " + cfmt("%g", product.get("base_increment")->num()), "INVALID_SIZE_PRECISION");
  }
  const Obj *lp = order.get("limit_price");
  if(lp && lp->truthy()) {
    double limit = lp->num();
    if(!multiple_of(limit, product.get("quote_increment")))
      return bad("price " + cfmt("%g", limit) + " not a multiple of " + cfmt("%g", product.get("quote_increment")->num()), "INVALID_PRICE_PRECISION");
    if(last && *last && *last == *last) {
      double through = order.get("side")->text() == "BUY" ? (limit / *last - 1) * 100 : (1 - limit / *last) * 100;
      if(through > max_through_pct) return bad("limit " + cfmt("%.2f", through) + "% through the last price", "INVALID_LIMIT_PRICE");
    }
  }
  return true;
}

class VirtualBroker : public Broker {
public:
  std::string path;
  TradeSettings settings;
  std::function<int64_t()> clock;
  int64_t bar_seconds = 300;
  std::map<std::string, Obj> products, books;
  Obj state;

  VirtualBroker(const std::string &p, const TradeSettings &s, std::function<int64_t()> c, int bar_minutes = 5)
      : path(p), settings(s), clock(std::move(c)), bar_seconds(bar_minutes * 60) {
    if(fs::exists(path)) {
      std::ifstream in(path);
      std::stringstream ss;
      ss << in.rdbuf();
      try { state = py::loads(ss.str()); }
      catch(const std::exception &e) { throw BrokerError("cannot read the virtual account " + path + ": " + e.what(), Obj(), ""); }
    } else {
      state = Obj::new_dict();
      state.set("created", Obj::str(Ledger::iso_et(clock()))); state.set("start_cash", s.val("virtual_cash", s.virtual_cash));
      state.set("cash", s.val("virtual_cash", s.virtual_cash)); state.set("positions", Obj::new_dict()); state.set("orders", Obj::new_dict());
      state.set("last", Obj::new_dict()); state.set("seq", Obj::integer(0));
      save();
    }
  }

  std::string account_id() const override { return "virtual account (" + path + ")"; }

  void save() {
    int64_t now = clock();
    Obj &orders = state["orders"];
    std::vector<std::string> drop;
    // placed_at is the naive US Eastern time of the trader's clock: compared as naive ET, as the Python does
    int64_t n = parse_iso(Ledger::iso_et(now));
    for(auto &p : orders.dict)
      if(!open_status(p.second["status"].text()) && n - parse_iso(p.second["placed_at"].text()) > 7 * 86400) drop.push_back(p.first);
    for(auto &d : drop) orders.pop(d);
    fs::create_directories(fs::path(path).parent_path());
    std::string tmp = (fs::path(path).parent_path() / (".account." + std::to_string(getpid()) + ".tmp")).string();
    {
      std::ofstream f(tmp, std::ios::binary);
      f << state.dumps(1);
    }
    fs::rename(tmp, path);
  }

  std::vector<Obj *> open(const std::string &product = "", const std::string &side = "") {
    std::vector<Obj *> out;
    for(auto &p : state["orders"].dict) {
      Obj &o = p.second;
      if(open_status(o["status"].text()) && (product.empty() || o["product"].text() == product) && (side.empty() || o["side"].text() == side))
        out.push_back(&o);
    }
    return out;
  }

  double cash() override {
    double fee = settings.maker_fee_pct / 100;
    py::Sum held;
    for(Obj *o : open("", "BUY")) held.add(((*o)["base_size"].num() - (*o)["filled_qty"].num()) * (*o)["limit_price"].num() * (1 + fee));
    return py::round(state["cash"].num() - held.value(), 2);
  }
  double total_cash() { return py::round(state["cash"].num(), 2); }
  Obj total_cash_obj() override { return state["cash"].kind == Obj::INT ? state["cash"] : Obj::number(total_cash()); }   // round(int, 2) is an int

  std::map<std::string, double> positions() override {
    std::map<std::string, double> out;
    for(auto &p : state["positions"].dict) if(p.second.num() > DUST) out[p.first] = p.second.num();
    return out;
  }
  std::vector<std::pair<std::string, double>> positions_ordered() {
    std::vector<std::pair<std::string, double>> out;
    for(auto &p : state["positions"].dict) if(p.second.num() > DUST) out.push_back({p.first, p.second.num()});
    return out;
  }

  opt last_price(const std::string &product) {
    const Obj *l = state["last"].get(product);
    if(!l) return std::nullopt;
    const Obj *p = l->get("price");
    if(!p || p->is_none()) return std::nullopt;
    return p->num();
  }

  void set_products(const std::vector<Obj> &rows) {
    for(auto &r : rows) { const Obj *p = r.get("product_id"); if(p && p->truthy()) products[p->text()] = r; }
  }
  void set_book(const Obj &b) { const Obj *p = b.get("product_id"); if(p && p->truthy()) books[p->text()] = b; }

  const Obj *facts(const std::string &p) const { auto it = products.find(p); return it == products.end() ? nullptr : &it->second; }

  bool tradable(const std::string &product) {
    const Obj *p = facts(product);
    if(!p) return true;
    const Obj *st = p->get("status");
    bool status_ok = !st || st->is_none() || (st->kind == Obj::STR && (st->s.empty() || st->s == "online"));
    const Obj *td = p->get("trading_disabled"), *co = p->get("cancel_only");
    return !((td && td->truthy()) || (co && co->truthy()) || !status_ok);
  }

  double spread_pct(const std::string &product, double close, double high, double low, double volume) {
    auto it = books.find(product);
    if(it != books.end()) {
      const Obj *sp = it->second.get("spread_pct");
      if(sp && !sp->is_none() && sp->num() == sp->num()) return sp->num();
    }
    if(volume != volume) return settings.virtual_spread_pct;
    double usd = close * volume;
    if(usd < settings.virtual_min_bar_volume_usd * 10 && close) return (high - low) / close * 100;
    return settings.virtual_spread_pct;
  }

  // update: new bars per product (in the trader's order): the last prices, then the fills of the open orders
  void update(const std::vector<std::pair<std::string, Bars>> &bars) override {
    int64_t now = clock();
    for(auto &pb : bars) {
      const std::string &product = pb.first;
      const Bars &df0 = pb.second;
      if(!df0.size()) continue;
      Obj last = Obj::new_dict();
      last.set("price", Obj::number(df0.close.back()));
      last.set("time", Obj::str(ts_et(df0.time.back())));
      state["last"].set(product, last);
      // dedupe (keep the last), sort by time
      std::map<int64_t, size_t> idx;
      for(size_t i = 0; i < df0.size(); i++) idx[df0.time[i]] = i;
      Bars df;
      for(auto &kv : idx) {
        size_t i = kv.second;
        df.time.push_back(kv.first); df.open.push_back(df0.open[i]); df.high.push_back(df0.high[i]); df.low.push_back(df0.low[i]);
        df.close.push_back(df0.close[i]); df.volume.push_back(df0.volume[i]);
      }
      size_t n = df.size();
      pd::Series rng(n);
      for(size_t i = 0; i < n; i++) rng[i] = df.high[i] - df.low[i];
      pd::Series atr = pd::rolling_mean(pd::shift(rng, 1), 12, 3);
      std::map<std::string, double> used;
      std::vector<Obj *> orders = open(product);
      std::stable_sort(orders.begin(), orders.end(), [](Obj *a, Obj *b) {
        bool x = (*a)["side"].text() != "SELL", y = (*b)["side"].text() != "SELL";
        if(x != y) return !x;
        return (*a)["placed_utc"].text() < (*b)["placed_utc"].text();
      });
      for(Obj *o : orders) {
        int64_t start = parse_iso((*o)["placed_utc"].text());
        const Obj *ck = o->get("checked_utc");
        if(ck && ck->truthy()) start = std::max(start, parse_iso(ck->text()));
        for(size_t i = 0; i < n; i++) {
          int64_t t = df.time[i];
          if(!(t + bar_seconds <= now) || t < start) continue;
          o->set("checked_utc", Obj::str(iso_utc(t + 1)));
          double prev_close = i ? df.close[i - 1] : NaN;
          bool have_prev = i > 0;
          if(bar_fill(*o, df, i, atr[i], have_prev ? df.time[i - 1] : 0, have_prev, prev_close, used)) break;
        }
      }
    }
    save();
  }

  bool bar_fill(Obj &o, const Bars &b, size_t i, double atr, int64_t prev_t, bool have_prev, double prev_close, std::map<std::string, double> &used) {
    const TradeSettings &s = settings;
    int64_t t = b.time[i];
    std::string product = o["product"].text();
    if(!tradable(product)) { o.set("why_not", Obj::str("product not tradable (status)")); return false; }
    double vol = b.volume[i];
    bool vol_known = vol == vol;
    if(vol_known && b.close[i] * vol < s.virtual_min_bar_volume_usd) { o.set("why_not", Obj::str("bar volume under the minimum")); return false; }
    bool reopen = have_prev && (t - prev_t) >= s.virtual_gap_minutes * 60;
    bool weekend = clock::to_et(t).weekend();
    double liq = weekend ? s.virtual_weekend_liquidity_factor : 1.0;
    double spread = spread_pct(product, b.close[i], b.high[i], b.low[i], vol);
    double rng = b.high[i] - b.low[i];
    bool fast = atr == atr && atr > 0 && rng > s.virtual_fast_range_atr * atr;
    double through = s.virtual_through_pct / 100;
    std::string key = product + "|" + ts_utc(t);
    double capacity = INFINITY;          // volume unknown: no participation cap
    if(vol_known) {
      auto u = used.find(key);
      double c = vol * s.virtual_participation_pct / 100 * liq - (u == used.end() ? 0.0 : u->second);
      capacity = c > 0.0 ? c : 0.0;        // max(0.0, x)
    }
    double remaining = o["base_size"].num() - o["filled_qty"].num();
    double qty = capacity < remaining ? capacity : remaining;      // min(remaining, capacity)
    if(qty < remaining) {
      const Obj *f = facts(product);
      const Obj *inc = f ? f->get("base_increment") : nullptr;
      if(inc && inc->truthy() && inc->num() == inc->num() && inc->num() > 0) qty = snap(qty, inc->num(), true);
    }
    if(qty <= DUST) { o.set("why_not", Obj::str("bar volume used up")); return false; }
    std::string cid = o["client_order_id"].text();
    auto limit_ok = [&](double price, bool buy) {
      bool hit = buy ? b.low[i] <= price * (1 - through) : b.high[i] >= price * (1 + through);
      if(hit) return true;
      bool touch = buy ? b.low[i] <= price : b.high[i] >= price;
      return touch && draw(cid + "|" + ts_utc(t)) < s.virtual_touch_fill_prob * liq;
    };
    double half = spread / 2 / 100, slip = s.slippage_pct / 100;
    std::string type = o["order_type"].text(), side = o["side"].text();
    if(type == "LIMIT" && side == "BUY") {
      double lp = o["limit_price"].num();
      bool gap_through = have_prev && prev_close == prev_close && prev_close > lp && b.open[i] < lp;
      if(reopen || fast || gap_through || spread > s.virtual_max_spread_pct) {
        o.set("why_not", Obj::str(reopen ? "reopen bar" : (fast || gap_through) ? "fast market" : "wide spread"));
        return false;
      }
      if(limit_ok(lp, true)) return fill(o, qty, lp, s.maker_fee_pct, &used, key);
      return false;
    }
    if(type == "LIMIT" && side == "SELL") {
      // a manual limit sell (manual.h; the CIP trader sells with brackets): a resting maker order
      double lp = o["limit_price"].num();
      if(b.high[i] >= lp) {
        if(reopen || fast || spread > s.virtual_max_spread_pct) {
          o.set("why_not", Obj::str(reopen ? "reopen bar" : fast ? "fast market" : "wide spread"));
          return false;
        }
        if(limit_ok(lp, false)) return fill(o, qty, lp, s.maker_fee_pct, &used, key);
      }
      return false;
    }
    if(type == "BRACKET") {
      double sp = o["stop_price"].num(), lp = o["limit_price"].num();
      if(s.stop_on_close) {     // stop_on_close (12/08): out on a closed 5 minute bar under the stop (12/04 ADA/NEAR filled at a
        // flash crash's low and were back 4% higher 10 minutes later); the hard backstop stop_backstop_pct under it still acts
        double bk = s.stop_backstop_pct > 0 ? sp * (1 - s.stop_backstop_pct / 100) : 0;
        if(bk > 0 && b.low[i] <= bk) {
          double price = (reopen || b.open[i] < bk) ? b.open[i] : fast ? b.low[i] : bk;
          return fill(o, qty, price * (1 - half - slip), s.taker_fee_pct, &used, key);
        }
        if(b.close[i] <= sp) return fill(o, qty, b.close[i] * (1 - half - slip), s.taker_fee_pct, &used, key);
      } else if(b.low[i] <= sp) {
        double price = (reopen || b.open[i] < sp) ? b.open[i] : fast ? b.low[i] : sp;
        return fill(o, qty, price * (1 - half - slip), s.taker_fee_pct, &used, key);
      }
      if(b.high[i] >= lp) {
        if(reopen || fast || spread > s.virtual_max_spread_pct) {
          o.set("why_not", Obj::str(reopen ? "reopen bar" : fast ? "fast market" : "wide spread"));
          return false;
        }
        if(limit_ok(lp, false)) return fill(o, qty, lp, s.maker_fee_pct, &used, key);
      }
      return false;
    }
    return false;
  }

  bool fill(Obj &o, double qty, double price, double fee_pct, std::map<std::string, double> *used, const std::string &key) {
    double value = qty * price;
    double fee = py::round(value * fee_pct / 100, 6);
    Obj &pos = state["positions"];
    std::string product = o["product"].text();
    Obj *cur = pos.getp(product);
    double have = cur ? cur->num() : 0.0;
    if(o["side"].text() == "BUY") {
      state.set("cash", Obj::number(state["cash"].num() - (value + fee)));
      pos.set(product, Obj::number(have + qty));
    } else {
      state.set("cash", Obj::number(state["cash"].num() + (value - fee)));
      double left = have - qty;
      pos.set(product, Obj::number(left > 0.0 ? left : 0.0));      // max(0.0, x)
    }
    double fq = o["filled_qty"].num();
    double done = fq + qty;
    const Obj *fpo = o.get("filled_price");
    double fp = fpo && fpo->truthy() ? fpo->num() : 0.0;
    double avg = done ? (fp * fq + price * qty) / done : price;
    o.set("filled_qty", Obj::number(done)); o.set("filled_price", Obj::number(avg));
    o.set("fee", Obj::number(o["fee"].num() + fee)); o.set("filled_at", Obj::str(Ledger::iso_et(clock())));
    o.pop("why_not");
    if(used) (*used)[key] += qty;
    if(done >= o["base_size"].num() * (1 - 1e-9) - DUST) {
      o.set("status", Obj::str("FILLED")); o.set("filled_qty", o["base_size"]);
      return true;
    }
    return false;
  }

  [[noreturn]] void reject(const std::string &cid, const std::string &why, const std::string &code) {
    throw BrokerError(cid + ": " + why, Obj::integer(400), code, "reject");
  }

  // place one order (an OrderIntent record); the same client_order_id twice returns the first order
  Obj place(const Obj &intent) override {
    std::string cid = intent.get("client_order_id")->text();
    if(Obj *o = state["orders"].getp(cid)) { Obj r = Obj::new_dict(); r.set("order_id", (*o)["order_id"]); return r; }
    const TradeSettings &s = settings;
    std::string product = intent.get("product")->text(), side = intent.get("side")->text(), type = intent.get("order_type")->text();
    double size = intent.get("base_size")->num();
    opt last = last_price(product);
    double fail = draw("api|" + cid);
    if(s.virtual_api_fail_pct && fail < s.virtual_api_fail_pct / 100 / 2)
      throw BrokerError(cid + ": rate limited (virtual)", Obj::integer(429), "RATE_LIMIT", "rate");
    if(size <= 0) reject(cid, "order size must be above 0", "INVALID_SIZE");
    if(const Obj *f = facts(product)) {
      std::string kind = type == "BRACKET" ? "LIMIT" : type;
      Obj check = Obj::new_dict();
      check.set("client_order_id", Obj::str(cid)); check.set("product_id", Obj::str(product)); check.set("side", Obj::str(side));
      check.set("kind", Obj::str(kind)); check.set("size", Obj::number(size));
      check.set("limit_price", kind == "LIMIT" ? *intent.get("limit_price") : Obj::none());
      check.set("post_only", Obj::boolean(false));
      if(side == "SELL" && type == "BRACKET") check.set("limit_price", Obj::none());
      std::string msg, code;
      if(!check_product_rules(check, *f, last, s.virtual_max_through_pct, msg, code)) reject(cid, msg, code);
      const Obj *adv = f->get("volume_24h");
      if(adv && adv->truthy() && adv->num() == adv->num() && size > adv->num() * s.virtual_max_order_pct_adv / 100)
        reject(cid, "size " + py::g(size, 8) + " over " + py::g(s.virtual_max_order_pct_adv, 6) + "% of the 24 h volume", "ORDER_TOO_LARGE");
    }
    if(side == "BUY") {
      // a market buy (a manual ticket's; the trader buys with limits) is checked at the last price and the taker fee
      const Obj *lpp = intent.get("limit_price");
      bool market = !lpp || lpp->is_none();
      if(market && !last) reject(cid, "no price for " + product, "NO_PRICE");
      double need = size * (market ? *last : lpp->num()) * (1 + (market ? s.taker_fee_pct : s.maker_fee_pct) / 100);
      if(need > cash() + 0.01) reject(cid, "insufficient cash (" + py::f(cash(), 2) + " for " + py::f(need, 2) + ")", "INSUFFICIENT_FUND");
    } else {
      auto ps = positions();
      double have = ps.count(product) ? ps[product] : 0.0;
      py::Sum working;
      for(Obj *o : open(product, "SELL")) working.add((*o)["base_size"].num() - (*o)["filled_qty"].num());
      double free = have - working.value();
      if(size > free * (1 + 1e-9) + DUST)
        reject(cid, "only " + py::g(free, 8) + " " + product + " free to sell, not " + py::g(size, 8), "INSUFFICIENT_FUND");
    }
    if(type == "MARKET" && !last) reject(cid, "no price for " + product, "NO_PRICE");
    state.set("seq", Obj::integer(state["seq"].i + 1));
    Obj o = intent;
    o.set("base_size", Obj::number(size));
    o.set("order_id", Obj::str("virtual-" + std::to_string(state["seq"].i)));
    o.set("status", Obj::str("OPEN")); o.set("filled_qty", Obj::number(0.0)); o.set("filled_price", Obj::none());
    o.set("fee", Obj::number(0.0)); o.set("placed_at", Obj::str(Ledger::iso_et(clock()))); o.set("placed_utc", Obj::str(iso_utc(clock())));
    Obj &stored = state["orders"].set(cid, o);
    if(last) {
      double half = s.virtual_spread_pct;
      auto it = books.find(product);
      if(it != books.end()) {
        const Obj *sp = it->second.get("spread_pct");
        if(sp && !sp->is_none() && sp->num() == sp->num()) half = sp->num();
      }
      half = half / 2 / 100;
      double slip = s.slippage_pct / 100, L = *last;
      if(type == "MARKET") fill(stored, size, L * (side == "SELL" ? 1 - half - slip : 1 + half + slip), s.taker_fee_pct, nullptr, "");
      else if(type == "LIMIT" && side == "BUY" && L <= stored["limit_price"].num()) {
        double a = stored["limit_price"].num(), b2 = L * (1 + half);
        fill(stored, size, b2 < a ? b2 : a, s.taker_fee_pct, nullptr, "");
      } else if(type == "LIMIT" && side == "SELL" && L >= stored["limit_price"].num()) {
        // a manual limit sell at or under the price (manual.h): marketable, a taker at the bid
        double a = stored["limit_price"].num(), b2 = L * (1 - half);
        fill(stored, size, b2 > a ? b2 : a, s.taker_fee_pct, nullptr, "");
      } else if(type == "BRACKET" && L <= stored["stop_price"].num()) fill(stored, size, L * (1 - half - slip), s.taker_fee_pct, nullptr, "");
      else if(type == "BRACKET" && L >= stored["limit_price"].num()) fill(stored, size, L * (1 - half), s.taker_fee_pct, nullptr, "");
    }
    save();
    if(s.virtual_api_fail_pct && fail < s.virtual_api_fail_pct / 100)
      throw BrokerError(cid + ": timeout after sending (virtual): order state unknown", Obj::none(), "TIMEOUT", "infra", true);
    Obj r = Obj::new_dict();
    r.set("order_id", (*state["orders"].getp(cid))["order_id"]);
    return r;
  }

  // order(cid): {status, filled_qty, filled_price, fee} or None
  bool order(const std::string &cid, Obj &out) override {
    Obj *o = state["orders"].getp(cid);
    if(!o) return false;
    out = Obj::new_dict();
    for(const char *k : {"status", "filled_qty", "filled_price", "fee"}) out.set(k, o->get(k) ? *o->get(k) : Obj::none());
    return true;
  }

  void cancel(const std::string &cid) override {
    Obj *o = state["orders"].getp(cid);
    if(!o) throw BrokerError(cid + ": no such order", Obj::none(), "NOT_FOUND", "reject");
    if(open_status((*o)["status"].text())) { o->set("status", Obj::str("CANCELLED")); save(); }
  }

  double size_step_of(const std::string &product, opt price) override {
    const Obj *f = facts(product);
    const Obj *inc = f ? f->get("base_increment") : nullptr;
    if(inc && inc->truthy() && inc->num() == inc->num() && inc->num() > 0) return inc->num();
    return size_step(price ? *price : 0);
  }

  double round_price(const std::string &product, double price, const std::string &kind) override {
    const Obj *f = facts(product);
    const Obj *inc = f ? f->get("quote_increment") : nullptr;
    if(inc && inc->truthy() && inc->num() == inc->num() && inc->num() > 0) return snap(price, inc->num(), kind != "sell");
    return *px(opt(price));
  }

  OrderIntent normalize(const OrderIntent &in) override {
    const Obj *f = facts(in.product);
    if(!f) return in;
    OrderIntent o = in;
    const Obj *inc = f->get("base_increment");
    if(inc && inc->truthy() && inc->num() == inc->num() && inc->num() > 0) o.base_size = snap(in.base_size, inc->num(), true);
    if(in.limit_price) o.limit_price = round_price(in.product, *in.limit_price, in.side == "BUY" ? "buy" : "sell");
    if(in.stop_price) o.stop_price = round_price(in.product, *in.stop_price, "stop");
    return o;
  }

  std::string product_problem(const std::string &product) override {
    const Obj *p = facts(product);
    if(!p) return "";
    const Obj *st = p->get("status"), *td = p->get("trading_disabled"), *co = p->get("cancel_only");
    bool status_ok = !st || st->is_none() || (st->kind == Obj::STR && (st->s.empty() || st->s == "online"));
    if((td && td->truthy()) || !status_ok) return "trading disabled";
    if(co && co->truthy()) return "cancel only";
    return "";
  }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_VIRTUAL_BROKER_H__
