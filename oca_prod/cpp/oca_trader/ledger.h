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
// ledger.h: the append-only JSONL journal of one trading day ($OCA_DATA/trading/coinbase/<mode>/<date>.jsonl;
// oca_public python/oca_trader/ledger.py's twin, the same lines). Every intent, refusal, place / cancel, status
// change, fill, error and kill is one line; the file is the audit trail and the source of what the trader owns:
// coins it did not buy are never touched. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_LEDGER_H__
#define __OCA_TRADER_LEDGER_H__

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "oca_clock.h"
#include "py_json.h"
#include "pyobj.h"

namespace oca {
namespace trader {

using py::Obj;

const double DUST = 1e-9;
inline bool open_status(const std::string &s) { return s == "PLACED" || s == "PENDING" || s == "OPEN" || s == "QUEUED"; }

inline double f_or(const Obj *o, double d = 0.0) { if(!o || o->is_none()) return d; double v = o->num(); return v; }
inline double or0(const Obj *o) { return o && o->truthy() ? o->num() : 0.0; }   // float(x or 0)

struct Holding {
  double bought = 0, cost = 0, sold = 0, proceeds = 0, fees = 0;
  double qty() const { double q = bought - sold; return q > DUST * std::max(1.0, bought) ? q : 0.0; }
  double avg_cost() const { return bought ? cost / bought : 0.0; }
  double realized() const { return proceeds - avg_cost() * sold - fees; }
};

// The ledger folded into what the trader and the risk checks need (dicts keep Python's insertion order)
struct DayState {
  std::vector<std::pair<std::string, Obj>> orders;            // client_order_id -> order record
  std::vector<std::pair<std::string, Holding>> holdings;      // product -> Holding
  std::map<std::string, std::string> entry_modes, exit_modes;
  std::vector<std::string> entry_mode_order, exit_mode_order;
  std::map<std::string, long long> exit_versions;
  std::map<std::string, double> stops;
  bool have_start_cash = false;
  Obj start_cash;
  long long placed = 0, error_streak = 0;
  bool flattened = false;

  Obj *order(const std::string &cid) { for(auto &p : orders) if(p.first == cid) return &p.second; return nullptr; }
  Holding &holding(const std::string &p) {
    for(auto &h : holdings) if(h.first == p) return h.second;
    holdings.push_back({p, Holding()});
    return holdings.back().second;
  }
  std::vector<Obj *> open_orders(const std::string &product = "", const std::string &purpose = "") {
    std::vector<Obj *> out;
    for(auto &p : orders) {
      Obj &o = p.second;
      if(open_status(o["status"].text()) && (product.empty() || o["product"].text() == product) &&
         (purpose.empty() || o["purpose"].text() == purpose))
        out.push_back(&o);
    }
    return out;
  }
  std::vector<std::pair<std::string, const Holding *>> held() const {
    std::vector<std::pair<std::string, const Holding *>> out;
    for(auto &h : holdings) if(h.second.qty() > 0) out.push_back({h.first, &h.second});
    return out;
  }
  bool holds(const std::string &p) const { for(auto &h : held()) if(h.first == p) return true; return false; }
  double working_buy_cost() {
    py::Sum s;
    for(Obj *o : open_orders("", "entry")) s.add(((*o)["base_size"].num() - or0(o->get("filled_qty"))) * or0(o->get("limit_price")));
    return s.value();
  }
  double exposure(const std::map<std::string, double> &prices) {
    py::Sum s;
    for(auto &h : held()) {
      auto it = prices.find(h.first);
      double p = it != prices.end() && it->second ? it->second : h.second->avg_cost();
      s.add(h.second->qty() * p);
    }
    return s.value() + working_buy_cost();
  }
  double day_pnl(const std::map<std::string, double> &prices = {}) const {
    py::Sum r, u;
    for(auto &h : holdings) r.add(h.second.realized());
    for(auto &h : held()) {
      auto it = prices.find(h.first);
      double p = it != prices.end() && it->second ? it->second : h.second->avg_cost();
      u.add(h.second->qty() * (p - h.second->avg_cost()));
    }
    return r.value() + u.value();
  }
  double fees() const { py::Sum s; for(auto &h : holdings) s.add(h.second.fees); return s.value(); }
  std::set<std::string> products_traded() const {
    std::set<std::string> out;
    for(auto &p : orders) {
      const Obj *pu = p.second.get("purpose");
      if(pu && pu->text() == "entry") out.insert(p.second.get("product")->text());
    }
    return out;
  }
};

class Ledger {
public:
  std::string path;
  std::function<int64_t()> clock;      // the instant (UTC); lines carry its US Eastern wall time
  std::vector<Obj> records;

  Ledger(const std::string &p, std::function<int64_t()> c) : path(p), clock(std::move(c)) {
    std::ifstream in(path);
    std::string line;
    while(std::getline(in, line)) {
      size_t a = line.find_first_not_of(" \t\r\n");
      if(a == std::string::npos) continue;
      try { records.push_back(py::loads(line)); } catch(...) { continue; }   // a torn last line from a crash
    }
  }

  static std::string iso_et(int64_t t) {      // datetime.isoformat(timespec='seconds') of the naive ET time
    clock::Local l = clock::to_et(t);
    char b[32];
    snprintf(b, sizeof(b), "%04d-%02u-%02uT%02d:%02d:%02d", l.year, l.month, l.day, l.hour, l.minute, l.second);
    return b;
  }

  // append(event, **data): {'time', 'event', **data}
  Obj append(const std::string &event, const std::vector<std::pair<std::string, Obj>> &data = {}) {
    Obj r = Obj::new_dict();
    r.set("time", Obj::str(iso_et(clock())));
    r.set("event", Obj::str(event));
    for(auto &kv : data) r.set(kv.first, kv.second);
    std::filesystem::create_directories(std::filesystem::path(path).parent_path());
    std::ofstream f(path, std::ios::app | std::ios::binary);
    f << r.dumps() << "\n";
    f.flush();
    // a ledger line that cannot be written ends the run (review 11/21 S6, as OSA): the ledger is the trader's memory of
    // its orders, so going on without it could lose an order
    if(!f) throw std::runtime_error("cannot write the ledger " + path + " (" + event + "): disk full or no permission");
    records.push_back(r);
    return r;
  }

  DayState state() const {
    DayState s;
    for(auto &r : records) {
      std::string ev = r.get("event") ? r.get("event")->text() : "";
      if(ev == "start_of_day" && !s.have_start_cash) {
        s.have_start_cash = true;
        s.start_cash = r.get("cash") ? *r.get("cash") : Obj::none();
      } else if(ev == "entry_mode") {
        std::string p = r.get("product")->text();
        if(!s.entry_modes.count(p)) { s.entry_modes[p] = r.get("mode")->text(); s.entry_mode_order.push_back(p); }
      } else if(ev == "exit_mode") {
        std::string p = r.get("product")->text();
        if(!s.exit_modes.count(p)) s.exit_mode_order.push_back(p);
        s.exit_modes[p] = r.get("mode")->text();
      } else if(ev == "placed") {
        Obj o = *r.get("intent");
        o.set("status", Obj::str("PLACED")); o.set("filled_qty", Obj::number(0.0)); o.set("filled_price", Obj::none());
        o.set("fee", Obj::number(0.0)); o.set("order_id", r.get("order_id") ? *r.get("order_id") : Obj::none());
        std::string cid = o["client_order_id"].text();
        bool found = false;
        for(auto &p : s.orders) if(p.first == cid) { p.second = o; found = true; }
        if(!found) s.orders.push_back({cid, o});
        s.placed++;
        if(o["purpose"].text() == "exit") {
          s.exit_versions[o["product"].text()] = r.get("version") ? r.get("version")->i : 1;
          const Obj *sp = o.get("stop_price");
          if(sp && !sp->is_none()) s.stops[o["product"].text()] = sp->num();
        }
      } else if(ev == "replaced") {
        Obj *o = s.order(r.get("client_order_id")->text());
        if(o) {
          for(const char *k : {"limit_price", "stop_price", "base_size"}) if(r.get(k)) o->set(k, *r.get(k));
          const Obj *sp = r.get("stop_price");
          if((*o)["purpose"].text() == "exit" && sp && !sp->is_none()) s.stops[(*o)["product"].text()] = sp->num();
        }
        s.placed++;
      } else if(ev == "stop_moved") {
        s.stops[r.get("product")->text()] = r.get("stop_price")->num();
      } else if(ev == "status") {
        Obj *o = s.order(r.get("client_order_id")->text());
        if(o) apply_fill(s, *o, r);
      } else if(ev == "error") {
        s.error_streak++;
      } else if(ev == "cycle_ok") {
        s.error_streak = 0;
      } else if(ev == "flattened") {
        s.flattened = true;
      }
    }
    return s;
  }

  static void apply_fill(DayState &s, Obj &o, const Obj &r) {
    double new_qty = or0(r.get("filled_qty")), old_qty = or0(o.get("filled_qty"));
    const Obj *price = r.get("filled_price");
    bool has_price = price && !price->is_none();
    double new_fee = or0(r.get("fee")), old_fee = or0(o.get("fee"));
    double delta = new_qty - old_qty;
    if(delta > 0 && has_price) {
      double value = new_qty * price->num() - old_qty * or0(o.get("filled_price"));
      Holding &h = s.holding(o["product"].text());
      if(o["side"].text() == "BUY") { h.bought += delta; h.cost += value; }
      else { h.sold += delta; h.proceeds += value; }
      double fd = new_fee - old_fee;
      h.fees += fd > 0.0 ? fd : 0.0;        // max(0.0, x): 0.0 unless x is greater
    }
    o.set("status", r.get("status") ? *r.get("status") : o["status"]);
    o.set("filled_qty", Obj::number(old_qty > new_qty ? old_qty : new_qty));      // max(new, old)
    o.set("filled_price", has_price ? *price : (o.get("filled_price") ? *o.get("filled_price") : Obj::none()));
    o.set("fee", Obj::number(new_fee > old_fee ? new_fee : old_fee));
  }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_LEDGER_H__
