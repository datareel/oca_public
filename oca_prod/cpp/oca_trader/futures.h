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
// futures.h: the short side through Coinbase US futures (owner 11/18: "add for shorting through futures"; Coinbase
// only; spot stays long only). The twin of oca_public's python/oca_trader futures.py, virtual_futures.py and
// shorts.py, the same ledger and account files:
//
//   futures_rows      the FUTURE records from Coinbase's public /market/products?product_type=FUTURE
//   contract_for      the perpetual when there is one, else the dated contract with the most open interest that
//                     expires more than 3 days out
//   margin / liquidation / stop_ok / funding   overnight short margin, liquidation ~ entry x (1 + rate x 0.8), the
//                     stop at most halfway to it, hourly funding on perps (shorts earn when the rate is positive)
//   VirtualFuturesBroker  SELL_STOP (the breakdown entry), BUY_BRACKET (the exit), BUY_MARKET (flatten); margin,
//                     liquidation, funding, fees; INSUFFICIENT_MARGIN and STOP_BEYOND_LIQUIDATION refusals
//   ShortTrader       plans from CIP's SHORT WATCH candidates, entries, exits, the flatten; ledger
//                     trading/coinbase/virtual_futures/<day>.jsonl
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_FUTURES_H__
#define __OCA_TRADER_FUTURES_H__

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "ledger.h"
#include "planner.h"
#include "providers.h"
#include "pyobj.h"
#include "trade_settings.h"
#include "virtual_broker.h"

namespace oca {
namespace trader {

// ---- the FUTURE record (records.FUTURE) ----
inline const std::vector<std::string> &FUTURE() {
  static const std::vector<std::string> v = {
      "product_id", "display_name", "root", "contract_size", "expiry", "perpetual", "funding_rate", "funding_interval_s",
      "intraday_long_margin", "intraday_short_margin", "overnight_long_margin", "overnight_short_margin", "open_interest", "price",
      "volume_24h", "quote_volume_24h", "price_increment", "base_min_size", "session_open", "trading_disabled", "cancel_only",
      "limit_only", "post_only", "source", "timestamp_utc"};
  return v;
}

inline std::vector<py::Row> futures_rows(providers::Coinbase &cb) {
  using providers::at; using providers::jnum; using providers::jval; using providers::truthy; using py::Value;
  auto data = cb.call("/products", {{"product_type", "FUTURE"}, {"limit", "500"}});
  std::string stamp = records::utc_iso(cb.now());
  std::vector<py::Row> rows;
  const auto *ps = at(data, "products");
  if(!ps || !ps->is_array()) return rows;
  for(auto &p : *ps) {
    providers::json empty = providers::json::object();
    const auto *fd = at(p, "future_product_details");
    const auto &f = fd && fd->is_object() ? *fd : empty;
    const auto *imp = at(f, "intraday_margin_rate"), *omp = at(f, "overnight_margin_rate");
    const auto &im = imp && imp->is_object() ? *imp : empty, &om = omp && omp->is_object() ? *omp : empty;
    std::string expiry = truthy(at(f, "contract_expiry")) ? at(f, "contract_expiry")->get<std::string>() : "";
    std::string interval = truthy(at(f, "funding_interval")) ? at(f, "funding_interval")->get<std::string>() : "";
    py::Row r;
    r["product_id"] = jval(at(p, "product_id"));
    r["display_name"] = at(p, "display_name") ? jval(at(p, "display_name")) : Value::str("");
    r["root"] = at(f, "contract_root_unit") ? jval(at(f, "contract_root_unit")) : Value::str("");
    r["contract_size"] = Value::number(jnum(at(f, "contract_size")));
    r["expiry"] = Value::str(expiry);
    r["perpetual"] = Value::boolean(expiry.substr(0, 4) >= "2080" || !interval.empty());
    r["funding_rate"] = Value::number(jnum(at(f, "funding_rate")));
    std::string iv = interval;
    while(!iv.empty() && iv.back() == 's') iv.pop_back();
    r["funding_interval_s"] = Value::number(interval.empty() ? records::nan() : py::num(iv));
    r["intraday_long_margin"] = Value::number(jnum(at(im, "long_margin_rate")));
    r["intraday_short_margin"] = Value::number(jnum(at(im, "short_margin_rate")));
    r["overnight_long_margin"] = Value::number(jnum(at(om, "long_margin_rate")));
    r["overnight_short_margin"] = Value::number(jnum(at(om, "short_margin_rate")));
    r["open_interest"] = Value::number(jnum(at(f, "open_interest")));
    r["price"] = Value::number(jnum(at(p, "price")));
    r["volume_24h"] = Value::number(jnum(at(p, "volume_24h")));
    r["quote_volume_24h"] = Value::number(jnum(at(p, "approximate_quote_24h_volume")));
    r["price_increment"] = Value::number(jnum(at(p, "price_increment")));
    r["base_min_size"] = Value::number(jnum(at(p, "base_min_size")));
    const auto *sd = at(p, "fcm_trading_session_details");
    const auto *iso = sd ? at(*sd, "is_session_open") : nullptr;
    r["session_open"] = Value::boolean(iso ? truthy(iso) : true);
    r["trading_disabled"] = Value::boolean(truthy(at(p, "trading_disabled")) || truthy(at(p, "is_disabled")));
    r["cancel_only"] = Value::boolean(truthy(at(p, "cancel_only")));
    r["limit_only"] = Value::boolean(truthy(at(p, "limit_only")));
    r["post_only"] = Value::boolean(truthy(at(p, "post_only")));
    r["source"] = Value::str(cb.name);
    r["timestamp_utc"] = Value::str(stamp);
    rows.push_back(py::ordered(r, FUTURE()));
  }
  return rows;
}

// ---- the rules (futures.py) ----
const double MAINT_FRACTION = 0.8, STOP_INSIDE = 0.5;
const int MIN_DAYS_TO_EXPIRY = 3;

inline double fnum(const Obj &f, const char *k) { const Obj *v = f.get(k); return v ? v->num() : NaN; }
inline double f_or0(const Obj &f, const char *k) { const Obj *v = f.get(k); return v && v->truthy() ? v->num() : 0.0; }   // f.get(k) or 0

inline const Obj *contract_for(const std::string &spot, const std::vector<Obj> &futures, int64_t now) {
  std::string root = spot.substr(0, spot.find('-'));
  for(auto &c : root) c = (char)toupper((unsigned char)c);
  std::vector<const Obj *> mine, perps, dated;
  for(auto &f : futures) {
    std::string r = f.get("root") ? f.get("root")->pystr() : "";
    if(!f.get("root") || !f.get("root")->truthy()) r = "";
    for(auto &c : r) c = (char)toupper((unsigned char)c);
    const Obj *td = f.get("trading_disabled");
    if(r == root && !(td && td->truthy())) mine.push_back(&f);
  }
  for(auto *f : mine) { const Obj *p = f->get("perpetual"); if(p && p->truthy()) perps.push_back(f); }
  auto best = [](const std::vector<const Obj *> &v) {
    const Obj *b = nullptr;
    double bv = 0;
    for(auto *f : v) { double x = f_or0(*f, "open_interest"); if(!b || x > bv) { b = f; bv = x; } }
    return b;
  };
  if(!perps.empty()) return best(perps);
  for(auto *f : mine) {
    const Obj *e = f->get("expiry");
    if(!e || e->kind != Obj::STR || e->s.size() < 19) continue;
    int64_t t = records::parse_utc(e->s.substr(0, 19) + "Z");
    if(t < 0) continue;
    if(t - now > MIN_DAYS_TO_EXPIRY * 86400) dated.push_back(f);
  }
  return dated.empty() ? nullptr : best(dated);
}

inline double notional(long long n, double price, const Obj &f) { return n * price * f_or0(f, "contract_size"); }
inline double margin_rate(const Obj &f) {
  double r = fnum(f, "overnight_short_margin");
  if(r != r) r = fnum(f, "intraday_short_margin");
  return r == r ? r : 1.0;
}
inline double fx_margin(long long n, double price, const Obj &f) { return notional(n, price, f) * margin_rate(f); }
inline double liquidation(double entry, const Obj &f) { return entry * (1 + margin_rate(f) * MAINT_FRACTION); }
inline bool stop_ok(double entry, double stop, const Obj &f) {
  double liq = liquidation(entry, f);
  return entry < stop && stop <= entry + (liq - entry) * STOP_INSIDE;
}
inline double funding(long long n, double price, const Obj &f, double hours) {
  const Obj *p = f.get("perpetual");
  double rate = fnum(f, "funding_rate");
  if(!(p && p->truthy()) || rate != rate) return 0.0;
  double iv = f_or0(f, "funding_interval_s");
  double periods = hours * 3600 / (iv ? iv : 3600);
  double paid_by_long = rate * notional(n, price, f) * periods;
  return -paid_by_long;
}

inline std::string pyfmt(const char *fmt, double v) { char b[64]; snprintf(b, sizeof(b), fmt, v); return b; }

// ---- the virtual futures broker (virtual_futures.py) ----
class VirtualFuturesBroker {
public:
  std::string path;
  TradeSettings s;
  std::function<int64_t()> clock;
  std::map<std::string, Obj> facts;
  int64_t bar_seconds = 300;
  Obj state;

  VirtualFuturesBroker(const std::string &p, const TradeSettings &st, std::function<int64_t()> c, const std::vector<Obj> &fs)
      : path(p), s(st), clock(std::move(c)) {
    for(auto &f : fs) facts[f.get("product_id")->text()] = f;
    if(fs::exists(path)) {
      std::ifstream in(path);
      std::stringstream ss;
      ss << in.rdbuf();
      state = py::loads(ss.str());
    } else {
      state = Obj::new_dict();
      state.set("created", Obj::str(Ledger::iso_et(clock()))); state.set("start_cash", st.val("virtual_futures_cash", st.virtual_futures_cash));
      state.set("cash", st.val("virtual_futures_cash", st.virtual_futures_cash)); state.set("positions", Obj::new_dict());
      state.set("orders", Obj::new_dict()); state.set("last", Obj::new_dict()); state.set("seq", Obj::integer(0));
      state.set("events", Obj::new_list());
      save();
    }
  }

  void save() {
    fs::create_directories(fs::path(path).parent_path());
    std::string tmp = (fs::path(path).parent_path() / (".account." + std::to_string(getpid()) + ".tmp")).string();
    { std::ofstream f(tmp, std::ios::binary); f << state.dumps(1); }
    fs::rename(tmp, path);
  }

  const Obj &fact(const std::string &p) { static Obj empty = Obj::new_dict(); auto it = facts.find(p); return it == facts.end() ? empty : it->second; }

  Obj margin_used_obj() {      // sum(p['margin'] ...): the int 0 when nothing is held
    bool any = false;
    py::Sum sum;
    for(auto &p : state["positions"].dict) { any = true; sum.add(p.second["margin"].num()); }
    return any ? Obj::number(sum.value()) : Obj::integer(0);
  }
  double free() {
    double held = 0.0;
    for(auto &p : state["orders"].dict) {
      Obj &o = p.second;
      if(o["status"].text() == "OPEN" && o["kind"].text() == "SELL_STOP")
        held += fx_margin(o["contracts"].i - o["filled"].i, o["trigger"].num(), fact(o["product"].text()));
    }
    return py::round(state["cash"].num() - margin_used_obj().num() - held, 2);
  }
  std::vector<std::pair<std::string, Obj *>> positions() {
    std::vector<std::pair<std::string, Obj *>> out;
    for(auto &p : state["positions"].dict) if(p.second["contracts"].truthy()) out.push_back({p.first, &p.second});
    return out;
  }
  double fee_of(long long n, double price, const Obj &f) { return notional(n, price, f) * s.futures_fee_pct / 100; }

  [[noreturn]] void reject(const std::string &cid, const std::string &why, const std::string &code) {
    throw BrokerError(cid + ": " + why, Obj::integer(400), code, "reject");
  }

  Obj place(const Obj &o) {
    std::string cid = o.get("client_order_id")->text(), product = o.get("product")->text(), kind = o.get("kind")->text();
    if(Obj *e = state["orders"].getp(cid)) return *e;
    auto it = facts.find(product);
    if(it == facts.end()) reject(cid, "unknown futures product " + product, "UNKNOWN_PRODUCT");
    const Obj &f = it->second;
    const Obj *so = f.get("session_open");
    if((f.get("trading_disabled") && f.get("trading_disabled")->truthy()) || (f.get("cancel_only") && f.get("cancel_only")->truthy()) ||
       !(so ? so->truthy() : true))
      reject(cid, "product not tradable now", "PRODUCT_TRADING_DISABLED");
    long long n = (long long)o.get("contracts")->num();
    double mn = f_or0(f, "base_min_size");
    if(n < (mn ? mn : 1)) reject(cid, "under the minimum size", "BELOW_MIN_SIZE");
    double inc = fnum(f, "price_increment");
    for(const char *k : {"trigger", "stop", "target"}) {
      const Obj *v = o.get(k);
      if(v && v->truthy() && inc && inc == inc) {
        double x = v->num();
        if(std::fabs(x / inc - std::nearbyint(x / inc)) > 1e-6)
          reject(cid, std::string(k) + " " + pyfmt("%g", x) + " not on the " + pyfmt("%g", inc) + " tick", "INVALID_PRICE_PRECISION");
      }
    }
    if(kind == "SELL_STOP") {
      double trig = o.get("trigger")->num();
      double need = fx_margin(n, trig, f) + fee_of(n, trig, f);
      if(need > free() + 0.01) reject(cid, "margin " + pyfmt("%.2f", need) + " over the free " + pyfmt("%.2f", free()), "INSUFFICIENT_MARGIN");
      if(!stop_ok(trig, o.get("stop")->num(), f))
        reject(cid, "stop " + pyfmt("%g", o.get("stop")->num()) + " too close to the liquidation " + pyfmt("%g", liquidation(trig, f)),
               "STOP_BEYOND_LIQUIDATION");
    }
    state.set("seq", Obj::integer(state["seq"].i + 1));
    Obj rec = o;
    rec.set("contracts", Obj::integer(n)); rec.set("filled", Obj::integer(0)); rec.set("avg", Obj::none()); rec.set("fee", Obj::number(0.0));
    rec.set("status", Obj::str("OPEN")); rec.set("order_id", Obj::str("vfut-" + std::to_string(state["seq"].i)));
    rec.set("placed_utc", Obj::str(iso_utc(clock())));
    Obj &stored = state["orders"].set(cid, rec);
    if(kind == "BUY_MARKET") {
      const Obj *l = state["last"].get(product);
      const Obj *lp = l ? l->get("price") : nullptr;
      if(!lp || lp->is_none()) reject(cid, "no price", "NO_PRICE");
      fill_buy(stored, n, lp->num() * (1 + half() + s.slippage_pct / 100), f, "FILLED");
    }
    save();
    return *state["orders"].getp(cid);
  }

  void cancel(const std::string &cid) {
    Obj *o = state["orders"].getp(cid);
    if(o && (*o)["status"].text() == "OPEN") { o->set("status", Obj::str("CANCELLED")); save(); }
  }

  double half() const { return s.virtual_spread_pct / 2 / 100; }

  void open_short(Obj &o, long long n, double price, const Obj &f) {
    const Obj *ck = o.get("checked_utc");
    Obj when = ck && ck->truthy() ? *ck : o["placed_utc"];
    std::string product = o["product"].text();
    Obj &positions_ = state["positions"];
    if(!positions_.has(product)) {
      Obj p = Obj::new_dict();
      p.set("contracts", Obj::integer(0)); p.set("entry", Obj::number(0.0)); p.set("margin", Obj::number(0.0));
      p.set("funded_utc", when); p.set("opened_utc", when);
      positions_.set(product, p);
    }
    Obj &pos = *positions_.getp(product);
    long long total = -pos["contracts"].i + n;
    pos.set("entry", Obj::number((pos["entry"].num() * (double)-pos["contracts"].i + price * n) / (double)total));
    pos.set("contracts", Obj::integer(-total));
    pos.set("margin", Obj::number(fx_margin(total, pos["entry"].num(), f)));
    pos.set("liquidation", Obj::number(liquidation(pos["entry"].num(), f)));
    double fee = fee_of(n, price, f);
    state.set("cash", Obj::number(state["cash"].num() - fee));
    o.set("filled", Obj::integer(o["filled"].i + n));
    o.set("avg", o["avg"].is_none() ? Obj::number(price) : Obj::number((o["avg"].num() * (double)(o["filled"].i - n) + price * n) / (double)o["filled"].i));
    o.set("fee", Obj::number(o["fee"].num() + fee));
    if(o["filled"].i >= o["contracts"].i) o.set("status", Obj::str("FILLED"));
  }

  void fill_buy(Obj &o, long long n, double price, const Obj &f, const std::string &status) {
    std::string product = o["product"].text();
    Obj *pos = state["positions"].getp(product);
    if(!pos || !(*pos)["contracts"].truthy()) { o.set("status", Obj::str("CANCELLED")); return; }
    long long have = -(*pos)["contracts"].i;
    if(have < n) n = have;                                  // min(n, -contracts)
    double pnl = ((*pos)["entry"].num() - price) * n * f_or0(f, "contract_size");
    double fee = fee_of(n, price, f);
    state.set("cash", Obj::number(state["cash"].num() + (pnl - fee)));
    (*pos).set("contracts", Obj::integer((*pos)["contracts"].i + n));
    (*pos).set("margin", Obj::number(fx_margin(-(*pos)["contracts"].i, (*pos)["entry"].num(), f)));
    o.set("filled", Obj::integer(o["filled"].i + n));
    o.set("avg", o["avg"].is_none() ? Obj::number(price) : Obj::number((o["avg"].num() * (double)(o["filled"].i - n) + price * n) / (double)o["filled"].i));
    o.set("fee", Obj::number(o["fee"].num() + fee));
    const Obj *op = o.get("pnl");
    o.set("pnl", Obj::number((op ? op->num() : 0.0) + pnl));
    bool flat = !(*pos)["contracts"].truthy();
    if(o["filled"].i >= o["contracts"].i || flat) o.set("status", Obj::str(status));
    if(flat) state["positions"].pop(product);
  }

  void update(const std::vector<std::pair<std::string, Bars>> &bars) {
    int64_t now = clock();
    for(auto &pb : bars) {
      const std::string &product = pb.first;
      const Bars &df0 = pb.second;
      if(!df0.size()) continue;
      const Obj &f = fact(product);
      Obj last = Obj::new_dict();
      last.set("price", Obj::number(df0.close.back()));
      state["last"].set(product, last);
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
      fund(product, f, now);
      for(size_t i = 0; i < n; i++) {
        int64_t t = df.time[i];
        if(!(t + bar_seconds <= now)) continue;
        std::string tiso = iso_utc(t);
        Obj *pos = state["positions"].getp(product);
        if(pos && (*pos)["contracts"].truthy()) {
          const Obj *lq = pos->get("liquidation");
          double liq = lq ? lq->num() : INFINITY;
          if(df.high[i] >= liq && tiso > (*pos)["opened_utc"].text()) {
            std::string lcid = "liq-" + product + "-" + tiso;
            Obj lo = Obj::new_dict();
            lo.set("client_order_id", Obj::str(lcid)); lo.set("product", Obj::str(product)); lo.set("kind", Obj::str("LIQUIDATION"));
            lo.set("contracts", Obj::integer(-(*pos)["contracts"].i)); lo.set("filled", Obj::integer(0)); lo.set("avg", Obj::none());
            lo.set("fee", Obj::number(0.0)); lo.set("status", Obj::str("OPEN")); lo.set("placed_utc", Obj::str(tiso));
            Obj &stored = state["orders"].set(lcid, lo);
            fill_buy(stored, stored["contracts"].i, liq * (1 + s.slippage_pct / 100), f, "LIQUIDATED");
            for(auto &p : state["orders"].dict)
              if(p.second["product"].text() == product && p.second["status"].text() == "OPEN" && p.second["kind"].text() == "BUY_BRACKET")
                p.second.set("status", Obj::str("CANCELLED"));
            continue;
          }
        }
        double a = atr[i];
        bool fast = a == a && a && (df.high[i] - df.low[i]) > s.virtual_fast_range_atr * a;
        double vol = df.volume[i];
        bool vk = vol == vol;
        double cap = vk ? vol * s.virtual_participation_pct / 100 : INFINITY;
        std::vector<Obj *> orders;
        for(auto &p : state["orders"].dict)
          if(p.second["product"].text() == product && p.second["status"].text() == "OPEN") orders.push_back(&p.second);
        std::stable_sort(orders.begin(), orders.end(), [](Obj *x, Obj *y) {
          bool a1 = (*x)["kind"].text() != "BUY_BRACKET", b1 = (*y)["kind"].text() != "BUY_BRACKET";
          return !a1 && b1;
        });
        for(Obj *op : orders) {
          Obj &o = *op;
          const Obj *ck = o.get("checked_utc");
          if(t < parse_iso(o["placed_utc"].text()) || (ck && ck->truthy() && tiso <= ck->text())) continue;
          o.set("checked_utc", Obj::str(tiso));
          long long left = o["contracts"].i - o["filled"].i;
          long long q = vk ? (long long)(cap < (double)left ? cap : (double)left) : left;
          if(q <= 0) continue;
          double slip = half() + s.slippage_pct / 100;
          std::string kind = o["kind"].text();
          if(kind == "SELL_STOP" && df.low[i] <= o["trigger"].num()) {
            double tr = o["trigger"].num();
            double p = (df.open[i] < tr ? df.open[i] : tr) * (1 - slip);
            if(fast) p = df.close[i] < p ? df.close[i] : p;
            open_short(o, q, p, f);
          } else if(kind == "BUY_BRACKET") {
            double st = o["stop"].num(), tg = o["target"].num();
            if(df.high[i] >= st) {
              double p = (df.open[i] > st ? df.open[i] : st) * (1 + slip);
              if(fast) p = df.high[i] > p ? df.high[i] : p;
              fill_buy(o, q, p, f, "FILLED");
              o.set("exit", Obj::str("stop"));
            } else if(df.low[i] <= tg * (1 - s.virtual_through_pct / 100) ||
                      (df.low[i] <= tg && draw(o["client_order_id"].text() + "|" + ts_utc(t)) < s.virtual_touch_fill_prob)) {
              fill_buy(o, q, tg, f, "FILLED");
              o.set("exit", Obj::str("target"));
            }
          }
        }
      }
    }
    save();
  }

  void fund(const std::string &product, const Obj &f, int64_t now) {
    Obj *pos = state["positions"].getp(product);
    const Obj *perp = f.get("perpetual");
    if(!pos || !(*pos)["contracts"].truthy() || !(perp && perp->truthy())) return;
    int64_t since = parse_iso((*pos)["funded_utc"].text());
    long long hours = (now - since) / 3600;
    if(now - since < 0) hours = -1;
    if(hours <= 0) return;
    const Obj *l = state["last"].get(product);
    double last = l && l->get("price") && l->get("price")->truthy() ? l->get("price")->num() : (*pos)["entry"].num();
    double paid = funding(-(*pos)["contracts"].i, last, f, (double)hours);
    state.set("cash", Obj::number(state["cash"].num() - paid));
    const Obj *fu = pos->get("funding");
    pos->set("funding", Obj::number((fu ? fu->num() : 0.0) + paid));
    pos->set("funded_utc", Obj::str(iso_utc(since + hours * 3600)));
  }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_FUTURES_H__
