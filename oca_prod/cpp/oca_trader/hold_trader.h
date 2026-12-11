// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/20/2026
// Date Last Modified: 11/27/2026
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
// hold_trader.h: the TAM / FAM hold trader (oca_public python/oca_trader/hold_trader.py's twin: the same files,
// ledger lines and book). Each model's plan book (screeners/<model>/reports/<model>_plans.json) followed on the
// model's own virtual account (trading/coinbase/virtual_<model>/): a plan's full size is hold_plan_dollars at its
// issued price; each run brings the plan's coins to what the plan book holds (market orders), and sells everything
// when the plan closes. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_HOLD_TRADER_H__
#define __OCA_TRADER_HOLD_TRADER_H__

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "ledger.h"
#include "planner.h"
#include "trade_settings.h"
#include "virtual_broker.h"

namespace oca {
namespace trader {

class HoldTrader {
public:
  std::string model, mode;
  TradeSettings settings;
  TradePaths paths;
  std::function<int64_t()> clock;
  std::function<Bars(const std::string &)> bars_loader;
  const KillSwitch *kill;
  VirtualBroker *broker;
  int64_t now;
  std::string dir, book_path;
  Ledger ledger;

  HoldTrader(const std::string &m, const TradeSettings &s, const TradePaths &p, std::function<int64_t()> c,
             std::function<Bars(const std::string &)> bl, const KillSwitch *k, VirtualBroker *b)
      : model(m), mode("virtual_" + m), settings(s), paths(p), clock(c), bars_loader(std::move(bl)), kill(k), broker(b), now(c()),
        dir(p.mode_dir("virtual_" + m)), book_path(p.mode_dir("virtual_" + m) + "/hold_book.json"),
        ledger(p.mode_dir("virtual_" + m) + "/" + clock::day_string(clock::oca_day(c())) + ".jsonl", c) {
    settings.virtual_cash = settings.hold_virtual_cash;
  }

  static std::string read_file(const std::string &p, bool &ok) {
    std::ifstream in(p);
    ok = (bool)in;
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
  }

  Obj load_book() {
    bool ok;
    std::string t = read_file(book_path, ok);
    if(!ok) return Obj::new_dict();
    try { Obj d = py::loads(t); return d.kind == Obj::DICT ? d : Obj::new_dict(); } catch(...) { return Obj::new_dict(); }
  }

  // json.dumps(book, indent=1, sort_keys=True): every dict's keys sorted
  static Obj sorted(const Obj &o) {
    if(o.kind == Obj::DICT) {
      std::vector<std::pair<std::string, Obj>> kv(o.dict.begin(), o.dict.end());
      std::sort(kv.begin(), kv.end(), [](auto &a, auto &b) { return a.first < b.first; });
      Obj out = Obj::new_dict();
      for(auto &x : kv) out.set(x.first, sorted(x.second));
      return out;
    }
    if(o.kind == Obj::LIST) { Obj out = Obj::new_list(); for(auto &x : o.list) out.push(sorted(x)); return out; }
    return o;
  }

  void save_book(const Obj &book) {
    std::filesystem::create_directories(dir);
    std::string tmp = book_path + ".tmp";
    { std::ofstream f(tmp, std::ios::binary); f << sorted(book).dumps(1) << "\n"; }
    std::filesystem::rename(tmp, book_path);
  }

  // id -> plan: the active plans, then the closed ones
  std::vector<std::pair<std::string, Obj>> plans() {
    std::vector<std::pair<std::string, Obj>> out;
    bool ok;
    std::string t = read_file(paths.data_dir + "/screeners/" + model + "/reports/" + model + "_plans.json", ok);
    if(!ok) return out;
    Obj d;
    try { d = py::loads(t); } catch(...) { return out; }
    auto has = [&](const std::string &id) { for(auto &p : out) if(p.first == id) return true; return false; };
    const Obj *act = d.get("active");
    if(act && act->kind == Obj::DICT)
      for(auto &kv : act->dict) {
        const Obj *id = kv.second.get("id");
        if(kv.second.kind == Obj::DICT && id && id->truthy()) out.push_back({id->pystr(), kv.second});
      }
    const Obj *cl = d.get("closed");
    if(cl && cl->kind == Obj::LIST)
      for(auto &p : cl->list) {
        const Obj *id = p.get("id");
        if(p.kind == Obj::DICT && id && id->truthy() && !has(id->pystr())) out.push_back({id->pystr(), p});
      }
    return out;
  }

  static bool active_status(const Obj *p) {
    const Obj *s = p ? p->get("status") : nullptr;
    return s && s->kind == Obj::STR && (s->s == "WAITING" || s->s == "OPEN");
  }
  static double f(const Obj &o, const char *k) { const Obj *v = o.get(k); return v && !v->is_none() ? v->num() : 0.0; }

  std::string run() {
    auto pl = plans();
    Obj book = load_book();
    auto plan_of = [&](const std::string &id) -> const Obj * { for(auto &p : pl) if(p.first == id) return &p.second; return nullptr; };
    std::set<std::string> idset;
    for(auto &p : pl) idset.insert(p.first);
    for(auto &kv : book.dict) if(f(kv.second, "held") > DUST) idset.insert(kv.first);
    std::vector<std::string> work;
    for(auto &id : idset) if(book.get(id) || active_status(plan_of(id))) work.push_back(id);
    std::set<std::string> prods;
    for(auto &id : work) {
      const Obj *src = plan_of(id) ? plan_of(id) : book.get(id);
      const Obj *pr = src ? src->get("product") : nullptr;
      if(pr && !pr->is_none()) prods.insert(pr->pystr());
    }
    std::vector<std::pair<std::string, Bars>> bars;
    if(!prods.empty() && bars_loader)
      for(auto &p : prods) {
        Bars b;
        try { b = bars_loader(p); } catch(const std::exception &) { continue; }
        if(b.size()) bars.push_back({p, b});
      }
    broker->update(bars);
    std::map<std::string, double> prices;
    for(auto &pb : bars) {
      Obj rd = reads(pb.second);
      const Obj *il = rd.get("Intraday_Last");
      if(il && il->truthy()) prices[pb.first] = il->num();
    }
    bool started = false;
    for(auto &r : ledger.records) if(r.get("event")->text() == "hold_run") started = true;
    if(!started) ledger.append("hold_run", {{"model", Obj::str(model)}, {"cash", broker->total_cash_obj()}});
    std::vector<std::string> moved;
    for(auto &id : work) {
      std::string note = follow(id, plan_of(id), book, prices);
      if(!note.empty()) moved.push_back(note);
    }
    save_book(book);
    std::vector<std::string> keys;
    for(auto &kv : book.dict) keys.push_back(kv.first);
    long n = 0;
    double value = 0.0;
    for(auto &kv : book.dict) {
      const Obj &v = kv.second;
      if(!(f(v, "held") > DUST)) continue;
      n++;
      auto it = prices.find(v.get("product")->pystr());
      double mark = it != prices.end() ? it->second : (f(v, "bought") ? f(v, "cost") / f(v, "bought") : 0.0);
      value += f(v, "held") * mark;
    }
    double cash = broker->total_cash();
    ledger.append("hold_ok", {{"plans", Obj::integer(n)}, {"cash", Obj::number(py::round(cash, 2))}, {"value", Obj::number(py::round(value, 2))}});
    std::string m = model;
    for(auto &c : m) c = (char)toupper((unsigned char)c);
    std::string out = m + " hold trader: " + std::to_string(n) + " plan" + (n == 1 ? "" : "s") + " held, cash " + py::f(cash, 2) + ", held " + py::f(value, 2);
    if(!moved.empty()) { out += "; "; for(size_t i = 0; i < moved.size(); i++) out += (i ? "; " : "") + moved[i]; }
    return out;
  }

  std::string follow(const std::string &pid, const Obj *plan, Obj &book, const std::map<std::string, double> &prices) {
    Obj *entry = book.getp(pid);
    const Obj *src = plan ? plan : entry;
    std::string product = src && src->get("product") ? src->get("product")->pystr() : "None";
    auto pit = prices.find(product);
    bool have_price = pit != prices.end();
    double price = have_price ? pit->second : 0;
    std::string now_iso = Ledger::iso_et(now);
    // an AI policy core's plan (oca_cores/agent.h write_hold_plans, 11/27): its own dollars (at the price now), stop and
    // target; the model's plans have none of these and follow the plan book as before
    const Obj *aid = plan ? plan->get("ai_dollars") : nullptr;
    bool ai = aid && !aid->is_none() && aid->num() > 0;
    if(ai && !entry) {
      if(!have_price) return "";
      double step = broker->size_step_of(product, price);
      double full = round_down(aid->num() / price, step);
      if(full <= 0) return "";
      Obj e = Obj::new_dict();
      e.set("product", Obj::str(product)); e.set("full", Obj::number(full)); e.set("held", Obj::number(0.0)); e.set("bought", Obj::number(0.0));
      e.set("sold", Obj::number(0.0)); e.set("cost", Obj::number(0.0)); e.set("proceeds", Obj::number(0.0)); e.set("fees", Obj::number(0.0));
      e.set("orders", Obj::integer(0)); e.set("opened", Obj::str(now_iso)); e.set("closed", Obj::none()); e.set("ai_dollars", *aid);
      entry = &book.set(pid, e);
    }
    if(ai && have_price && entry->get("ai_dollars") && std::fabs(entry->get("ai_dollars")->num() - aid->num()) > 0.005) {   // resized
      entry->set("full", Obj::number(round_down(aid->num() / price, broker->size_step_of(product, price))));
      entry->set("ai_dollars", *aid);
    }
    std::string ai_exit;
    if(ai && have_price && !(entry->get("exit_reason") && entry->get("exit_reason")->truthy())) {
      const Obj *st = plan->get("stop"), *tg = plan->get("target");
      if(st && !st->is_none() && st->num() > 0 && price <= st->num()) ai_exit = "at or under the AI's stop " + py::g(st->num(), 8);
      else if(tg && !tg->is_none() && tg->num() > 0 && price >= tg->num()) ai_exit = "at or over the AI's target " + py::g(tg->num(), 8);
      if(!ai_exit.empty() && f(*entry, "held") > DUST) entry->set("exit_reason", Obj::str(ai_exit));
      else ai_exit.clear();
    }
    bool ai_done = ai && entry->get("exit_reason") && entry->get("exit_reason")->truthy();   // sold at its stop / target: not again
    if(!entry) {
      const Obj *iss = plan ? plan->get("issued_price") : nullptr;
      if(!iss || iss->is_none() || !(iss->num() > 0)) return "";
      double issued = iss->num();
      double step = broker->size_step_of(product, issued);
      double full = round_down(settings.hold_plan_dollars / issued, step);
      if(full <= 0) return "";
      Obj e = Obj::new_dict();
      e.set("product", Obj::str(product)); e.set("full", Obj::number(full)); e.set("held", Obj::number(0.0)); e.set("bought", Obj::number(0.0));
      e.set("sold", Obj::number(0.0)); e.set("cost", Obj::number(0.0)); e.set("proceeds", Obj::number(0.0)); e.set("fees", Obj::number(0.0));
      e.set("orders", Obj::integer(0)); e.set("opened", Obj::str(now_iso)); e.set("closed", Obj::none());
      entry = &book.set(pid, e);
    }
    bool active = active_status(plan) && !ai_done;
    const Obj *ph = plan ? plan->get("held") : nullptr;
    double plan_held = ph && ph->truthy() ? ph->num() : 0.0;
    double target = active ? f(*entry, "full") * plan_held : 0.0;
    double held = f(*entry, "held");
    double delta = target - held;
    const Obj *closed = entry->get("closed");
    if(!have_price || std::fabs(delta) * price < settings.min_order_dollars) {
      if(!active && held <= DUST && !(closed && closed->truthy())) entry->set("closed", Obj::str(now_iso));
      return "";
    }
    std::string side = delta > 0 ? "BUY" : "SELL";
    if(side == "BUY" && kill && kill->tripped()) return "";
    double step = broker->size_step_of(product, price);
    double ad = std::fabs(delta);
    double size = round_down(side == "BUY" ? ad : (ad <= held ? ad : held), step);
    if(side == "SELL" && !active) size = held;
    if(size <= DUST) return "";
    long long n = entry->get("orders")->i + 1;
    entry->set("orders", Obj::integer(n));
    std::string cid = "oh-" + pid + "-" + std::to_string(n);
    OrderIntent in;
    in.product = product; in.leg = "h" + std::to_string(n); in.side = side; in.order_type = "MARKET"; in.base_size = size;
    in.client_order_id = cid; in.purpose = side == "BUY" ? "entry" : "exit";
    in = broker->normalize(in);
    Obj res;
    try { res = broker->place(in.record()); }
    catch(const BrokerError &e) {
      std::string msg = e.what();
      ledger.append("refused", {{"plan", Obj::str(pid)}, {"product", Obj::str(product)}, {"side", Obj::str(side)}, {"size", Obj::number(in.base_size)},
                                {"code", e.code.empty() ? Obj::none() : Obj::str(e.code)}, {"message", Obj::str(msg.substr(0, 300))}});
      return side + " " + product + " refused (" + (e.code.empty() ? msg : e.code) + ")";
    }
    std::string why;
    if(active) {
      char b[96];
      snprintf(b, sizeof(b), "the plan holds %.4g of its full size", plan_held);
      why = b;
    } else if(ai_done) {
      why = entry->get("exit_reason")->pystr();
    } else {
      const Obj *st = plan ? plan->get("status") : nullptr;
      why = "the plan is " + (st && st->truthy() ? st->pystr() : std::string("gone"));
    }
    const Obj *oid = res.get("order_id");
    ledger.append("placed", {{"plan", Obj::str(pid)}, {"intent", in.record()}, {"order_id", oid ? *oid : Obj::none()}, {"why", Obj::str(why)}});
    Obj d;
    if(!broker->order(cid, d)) d = Obj::new_dict();
    std::vector<std::pair<std::string, Obj>> data = {{"client_order_id", Obj::str(cid)}, {"product", Obj::str(product)}};
    for(auto &kv : d.dict) data.push_back(kv);
    ledger.append("status", data);
    double q = or0(d.get("filled_qty")), fee = or0(d.get("fee"));
    const Obj *px = d.get("filled_price");
    if(q > 0 && px && !px->is_none()) {
      double p = px->num();
      if(side == "BUY") {
        entry->set("held", Obj::number(f(*entry, "held") + q));
        entry->set("bought", Obj::number(f(*entry, "bought") + q));
        entry->set("cost", Obj::number(f(*entry, "cost") + q * p));
      } else {
        double h = f(*entry, "held") - q;
        entry->set("held", Obj::number(0.0 >= h ? 0.0 : h));    // max(0.0, held - q)
        entry->set("sold", Obj::number(f(*entry, "sold") + q));
        entry->set("proceeds", Obj::number(f(*entry, "proceeds") + q * p));
      }
      entry->set("fees", Obj::number(f(*entry, "fees") + fee));
      if(!active && f(*entry, "held") <= DUST) entry->set("closed", Obj::str(now_iso));
    }
    char b[96];
    snprintf(b, sizeof(b), "%.8g", q);
    std::string sl = side == "BUY" ? "buy" : "sell";
    return sl + " " + b + " " + product;
  }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_HOLD_TRADER_H__
