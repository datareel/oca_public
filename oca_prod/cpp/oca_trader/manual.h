// ----------------------------------------------------------- //
// C++ Header File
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
// manual.h: manual trades (oca_public python/oca_trader/manual.py's twin: the same files, ledger lines and
// status.json): a person's tickets that the trader places and works for them, outside the CIP plan.
//
//   BUY   a ladder of limit buys (or one market buy) with an optional stop and sell targets for what fills:
//         brackets (targets + stop), limit sells (targets alone) or a stop the trader watches (a stop alone)
//   SELL  a ladder of limit sells (or one market sell) of coins manual tickets bought, never anything else
// Files: <mode dir>/manual/tickets/<id>.json (+ <id>.cancel, <id>.change.<n>.json), manual.jsonl, status.json.
// Never in the trader's limits, never flattened; the kill switch holds manual buys; the CIP trader keeps out of a
// manual coin. Client order ids ocm<id><leg>v<n>. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_MANUAL_H__
#define __OCA_TRADER_MANUAL_H__

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "broker.h"
#include "ledger.h"
#include "planner.h"
#include "trade_settings.h"
#include "py_json.h"

namespace oca {
namespace trader {

namespace mfs = std::filesystem;

struct ManualTicket {
  Obj doc;                       // the ticket file (id set from the file name)
  std::string status = "new";
  Obj plan;                      // none until accepted
  long long version = 0;
  std::set<std::string> requests, refused_legs;
  bool warned_kill = false;
};

// _f(v): float(v), None for missing / not a number / NaN
inline Obj m_f(const Obj *v) {
  if(!v || v->is_none()) return Obj::none();
  double x;
  if(v->kind == Obj::INT) x = (double)v->i;
  else if(v->kind == Obj::FLOAT) x = v->f;
  else if(v->kind == Obj::BOOL) x = v->b ? 1.0 : 0.0;
  else if(v->kind == Obj::STR) {
    std::string s = v->s;
    while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
    while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
    char *end = nullptr;
    x = strtod(s.c_str(), &end);
    if(s.empty() || (end && *end)) return Obj::none();
  } else return Obj::none();
  if(std::isnan(x)) return Obj::none();
  return Obj::number(x);
}

inline std::string m_upper(std::string s) { for(auto &c : s) c = (char)toupper((unsigned char)c); return s; }

// %r of a value as Python prints it (strings in single quotes)
inline std::string m_repr(const Obj *v) {
  if(!v || v->is_none()) return "None";
  if(v->kind == Obj::STR) return "'" + v->s + "'";
  return v->pystr();
}

// plan_of(doc): the tradable part of a ticket or a change
inline Obj m_plan_of(const Obj &doc) {
  Obj p = Obj::new_dict();
  const Obj *ot = doc.get("order_type");
  p.set("order_type", Obj::str(m_upper(ot && ot->truthy() ? ot->pystr() : "LIMIT")));
  for(const char *k : {"tranches", "targets"}) {
    Obj list = Obj::new_list();
    const Obj *src = doc.get(k);
    if(src && src->kind == Obj::LIST)
      for(auto &t : src->list) {
        Obj e = Obj::new_dict();
        e.set("price", m_f(t.get("price")));
        e.set("size", m_f(t.get("size")));
        list.push(e);
      }
    if(std::string(k) == "tranches") { p.set("tranches", list); p.set("stop", m_f(doc.get("stop"))); }
    else p.set("targets", list);
  }
  return p;
}

inline double m_or0(const Obj &v) { return v.is_none() ? 0.0 : v.num(); }      // (x or 0)

inline std::vector<std::string> m_problems(const Obj &ticket, const Obj &plan) {
  std::vector<std::string> out;
  static const std::regex id_re("^m[0-9]{12}[0-9a-f]{4}$"), prod_re("[A-Z0-9]{1,15}-[A-Z]{2,5}");
  const Obj *id = ticket.get("id");
  std::string ids = id ? id->pystr() : "";
  if(!std::regex_match(ids, id_re)) out.push_back("bad ticket id " + m_repr(id));
  const Obj *pr = ticket.get("product");
  std::string product = pr ? pr->pystr() : "";
  if(!std::regex_match(product, prod_re)) out.push_back("product '" + product + "' is not a Coinbase product id like BTC-USD");
  const Obj *side = ticket.get("side");
  std::string sd = side && side->kind == Obj::STR ? side->s : "";
  if(sd != "BUY" && sd != "SELL") out.push_back("side " + m_repr(side) + " is not BUY or SELL");
  std::string ot = plan.get("order_type")->text();
  if(ot != "LIMIT" && ot != "MARKET") out.push_back("order type '" + ot + "' is not LIMIT or MARKET");
  const Obj *du = ticket.get("duration");
  std::string dus = du ? (du->kind == Obj::STR ? du->s : "\x01") : "gtc";
  if(dus != "gtc" && dus != "day") out.push_back("duration " + m_repr(du) + " is not gtc or day");
  const auto &tr = plan.get("tranches")->list;
  const auto &tg = plan.get("targets")->list;
  if(tr.empty()) out.push_back("no tranche to trade");
  if(tr.size() > 9 || tg.size() > 9) out.push_back("at most 9 tranches and 9 targets");
  if(ot == "MARKET" && tr.size() != 1) out.push_back("a market order is one tranche (scale with limit orders)");
  for(size_t i = 0; i < tr.size(); i++) {
    if(!(m_or0(*tr[i].get("size")) > 0)) out.push_back("tranche " + std::to_string(i + 1) + ": the size must be above 0");
    if(ot == "LIMIT" && !(m_or0(*tr[i].get("price")) > 0)) out.push_back("tranche " + std::to_string(i + 1) + ": a limit order needs a price");
  }
  for(size_t i = 0; i < tg.size(); i++)
    if(!(m_or0(*tg[i].get("size")) > 0) || !(m_or0(*tg[i].get("price")) > 0))
      out.push_back("target " + std::to_string(i + 1) + " needs a price and a size above 0");
  const Obj &stop = *plan.get("stop");
  if(!stop.is_none() && stop.num() <= 0) out.push_back("the stop must be above 0");
  if(sd == "BUY" && ot == "LIMIT" && !tr.empty()) {
    double low = m_or0(*tr[0].get("price")), high = low;
    for(auto &t : tr) { double v = m_or0(*t.get("price")); if(v < low) low = v; if(v > high) high = v; }
    if(!stop.is_none() && stop.num() >= low) out.push_back("the stop must be under every buy price");
    bool bad = false;
    for(auto &t : tg) if(m_or0(*t.get("price")) <= high) bad = true;
    if(bad) out.push_back("every target must be over every buy price");
  }
  if(sd == "SELL" && !tg.empty()) out.push_back("a sell ticket has no targets (its tranches are the sells)");
  if(sd == "SELL" && !stop.is_none() && ot == "LIMIT" && !tr.empty()) {
    double low = m_or0(*tr[0].get("price"));
    for(auto &t : tr) { double v = m_or0(*t.get("price")); if(v < low) low = v; }
    if(stop.num() >= low) out.push_back("the stop must be under every sell price");
  }
  return out;
}

inline std::string m_cid(const std::string &tid, const std::string &leg, long long version) {
  return "ocm" + tid.substr(1) + leg + "v" + std::to_string(version);
}
inline std::string m_ticket_of(const std::string &c) { return c.rfind("ocm", 0) == 0 ? "m" + c.substr(3, 16) : ""; }
inline long long m_pversion(const std::string &c) {
  static const std::regex re("v([0-9]+)");
  std::smatch m;
  std::string rest = c.size() > 19 ? c.substr(19) : "";
  return std::regex_search(rest, m, re) ? std::stoll(m[1]) : 0;
}
inline long long m_xversion(const std::string &c) {
  static const std::regex re("v[0-9]+x([0-9]+)$");
  std::smatch m;
  return std::regex_search(c, m, re) ? std::stoll(m[1]) : 0;
}
inline long long m_change_no(const std::string &name) {
  static const std::regex re("\\.change\\.([0-9]+)\\.json$");
  std::smatch m;
  return std::regex_search(name, m, re) ? std::stoll(m[1]) : 0;
}

inline std::string m_join(const std::vector<std::string> &v, const std::string &sep) {
  std::string o;
  for(size_t i = 0; i < v.size(); i++) o += (i ? sep : "") + v[i];
  return o;
}

class ManualTrader {
public:
  const TradeSettings *limits = nullptr;            // live modes: the live limits manual BUYs must keep (S4)
  std::function<double()> other_exposure;           // live modes: what the CIP trader has in use
  std::string mode;
  Broker *broker;
  std::function<int64_t()> clock;
  std::function<Bars(const std::string &)> bars_loader;
  const KillSwitch *kill;
  std::string dir, tickets_dir;
  Ledger ledger;

  ManualTrader(const std::string &m, const TradePaths &paths, Broker *b, std::function<int64_t()> c,
               std::function<Bars(const std::string &)> bl, const KillSwitch *k)
      : mode(m), broker(b), clock(c), bars_loader(std::move(bl)), kill(k), dir(paths.mode_dir(m) + "/manual"),
        tickets_dir(paths.mode_dir(m) + "/manual/tickets"), ledger(paths.mode_dir(m) + "/manual/manual.jsonl", c) {}

  // ---- reading ----
  std::vector<std::string> ticket_ids() const {
    std::vector<std::string> out;
    std::error_code ec;
    static const std::regex re("m[0-9a-f]{16}\\.json");
    for(auto &e : mfs::directory_iterator(tickets_dir, ec)) {
      std::string n = e.path().filename().string();
      if(std::regex_match(n, re)) out.push_back(n.substr(0, n.size() - 5));
    }
    std::sort(out.begin(), out.end());
    return out;
  }

  std::vector<std::pair<std::string, ManualTicket>> tickets() const {
    std::vector<std::pair<std::string, ManualTicket>> out;
    for(auto &id : ticket_ids()) {
      ManualTicket t;
      try {
        std::ifstream in(tickets_dir + "/" + id + ".json");
        std::stringstream ss;
        ss << in.rdbuf();
        t.doc = py::loads(ss.str());
      } catch(...) { t.doc = Obj::new_dict(); }
      if(t.doc.kind != Obj::DICT) t.doc = Obj::new_dict();
      t.doc.set("id", Obj::str(id));
      out.push_back({id, t});
    }
    auto find = [&](const std::string &id) -> ManualTicket * { for(auto &p : out) if(p.first == id) return &p.second; return nullptr; };
    for(auto &r : ledger.records) {
      const Obj *tk = r.get("ticket");
      if(!tk || tk->kind != Obj::STR) continue;
      ManualTicket *t = find(tk->s);
      if(!t) continue;
      std::string ev = r.get("event")->text();
      if(ev == "ticket") {
        t->status = r.get("status")->text();
        if(r.has("plan")) { t->plan = *r.get("plan"); if(r.get("version")) t->version = r.get("version")->i; }
      } else if(ev == "changed") {
        t->plan = *r.get("plan");
        t->version = r.get("version")->i;
      } else if(ev == "request_done") t->requests.insert(r.get("request")->text());
      else if(ev == "held_by_kill") t->warned_kill = true;
      else if(ev == "rejected") t->refused_legs.insert(r.get("leg") ? r.get("leg")->pystr() : "None");
    }
    return out;
  }

  std::set<std::string> products_in_use() const {
    DayState st = ledger.state();
    std::set<std::string> busy;
    for(auto &h : st.held()) busy.insert(h.first);
    for(Obj *o : st.open_orders()) busy.insert((*o)["product"].text());
    for(auto &p : tickets())
      if(p.second.status == "new" || p.second.status == "active") {
        const Obj *pr = p.second.doc.get("product");
        busy.insert(pr ? pr->pystr() : "");
      }
    busy.erase("");
    return busy;
  }

  // ---- the work of one cycle ----
  std::string work() {
    auto tickets = this->tickets();
    if(tickets.empty() && ledger.records.empty()) return "no manual tickets";
    std::string today = clock::day_string(clock::oca_day(clock()));
    for(auto &p : tickets) {
      ManualTicket &t = p.second;
      if(t.status != "new") continue;
      Obj plan = m_plan_of(t.doc);
      auto why = m_problems(t.doc, plan);
      if(!why.empty()) {
        set_ticket(p.first, "refused", {{"reason", Obj::str(m_join(why, "; "))}});
        t.status = "refused";
      } else {
        set_ticket(p.first, "active", {{"plan", plan}, {"version", Obj::integer(1)}, {"product", *t.doc.get("product")}, {"side", *t.doc.get("side")}});
        t.status = "active"; t.plan = plan; t.version = 1;
      }
    }
    std::vector<std::pair<std::string, ManualTicket *>> active;
    for(auto &p : tickets) if(p.second.status == "active") active.push_back({p.first, &p.second});
    DayState st = ledger.state();
    std::set<std::string> ps;
    for(auto &a : active) ps.insert(a.second->doc.get("product")->text());
    for(auto &h : st.held()) ps.insert(h.first);
    for(Obj *o : st.open_orders()) ps.insert((*o)["product"].text());
    std::map<std::string, double> prices;
    if(!ps.empty() && bars_loader) {
      std::vector<std::pair<std::string, Bars>> bars;
      for(auto &p : ps) {
        Bars b;
        try { b = bars_loader(p); } catch(const std::exception &) { continue; }
        if(b.size()) bars.push_back({p, b});
      }
      broker->update(bars);
      for(auto &pb : bars) {
        Obj rd = reads(pb.second);
        const Obj *il = rd.get("Intraday_Last");
        if(il && il->truthy()) prices[pb.first] = il->num();
      }
    }
    sync();
    std::vector<std::string> notes;
    std::sort(active.begin(), active.end(), [](auto &a, auto &b) { return a.first < b.first; });
    for(auto &a : active) {
      try { notes.push_back(work_ticket(a.first, *a.second, prices, today)); }
      catch(const BrokerError &e) {
        ledger.append("error", {{"ticket", Obj::str(a.first)}, {"message", Obj::str(cut300(e.what()))},
                                {"code", e.code.empty() ? Obj::none() : Obj::str(e.code)}});
        notes.push_back(a.first + ": broker error " + (e.code.empty() ? std::string(e.what()) : e.code));
      }
    }
    write_status(prices);
    st = ledger.state();
    size_t na = active.size(), nh = st.held().size();
    std::vector<std::string> ns;
    for(auto &n : notes) if(!n.empty()) ns.push_back(n);
    return "manual: " + std::to_string(na) + " active ticket" + (na == 1 ? "" : "s") + ", holding " + std::to_string(nh) + " coin" +
           (nh == 1 ? "" : "s") + (ns.empty() ? "" : "; " + m_join(ns, "; "));
  }

  // status.json: the tickets and the manual holdings (the window reads it)
  void write_status(const std::map<std::string, double> &prices) {
    DayState st = ledger.state();
    Obj out = Obj::new_dict();
    out.set("time", Obj::str(Ledger::iso_et(clock())));
    out.set("mode", Obj::str(mode));
    out.set("tickets", Obj::new_list());
    Obj hold = Obj::new_dict();
    auto held = st.held();
    std::sort(held.begin(), held.end(), [](auto &a, auto &b) { return a.first < b.first; });
    for(auto &h : held) {
      Obj e = Obj::new_dict();
      e.set("qty", Obj::number(py::round(h.second->qty(), 10)));
      e.set("avg_cost", Obj::number(py::round(h.second->avg_cost(), 10)));
      auto it = prices.find(h.first);
      e.set("last", it != prices.end() ? Obj::number(it->second) : Obj::none());
      hold.set(h.first, e);
    }
    out.set("holdings", hold);
    Obj &list = out["tickets"];
    for(auto &p : tickets()) {
      const std::string &tid = p.first;
      ManualTicket &t = p.second;
      Obj e = Obj::new_dict();
      e.set("id", Obj::str(tid));
      e.set("status", Obj::str(t.status));
      const Obj *g;
      e.set("product", (g = t.doc.get("product")) ? *g : Obj::none());
      e.set("side", (g = t.doc.get("side")) ? *g : Obj::none());
      e.set("version", Obj::integer(t.version));
      e.set("plan", t.plan.truthy() ? t.plan : m_plan_of(t.doc));
      e.set("note", (g = t.doc.get("note")) ? *g : Obj::str(""));
      e.set("created", (g = t.doc.get("created")) ? *g : Obj::none());
      e.set("duration", (g = t.doc.get("duration")) ? *g : Obj::str("gtc"));
      e.set("bought", Obj::number(py::round(filled(tid, "entry"), 10)));
      e.set("sold", Obj::number(py::round(filled(tid, "exit"), 10)));
      Obj orders = Obj::new_list();
      for(auto &op : st.orders) {
        const Obj &o = op.second;
        if(m_ticket_of(op.first) != tid) continue;
        if(!(open_status(o.get("status")->text()) || or0(o.get("filled_qty")) > 0)) continue;
        Obj x = Obj::new_dict();
        for(const char *k : {"client_order_id", "leg", "side", "order_type", "base_size", "limit_price", "stop_price", "status", "filled_qty", "filled_price"})
          x.set(k, o.get(k) ? *o.get(k) : Obj::none());
        orders.push(x);
      }
      e.set("orders", orders);
      std::string reason;
      for(auto it = ledger.records.rbegin(); it != ledger.records.rend(); ++it) {
        const Obj *tk = it->get("ticket"), *rs = it->get("reason");
        if(tk && tk->kind == Obj::STR && tk->s == tid && it->get("event")->text() == "ticket" && rs && rs->truthy()) { reason = rs->pystr(); break; }
      }
      e.set("reason", Obj::str(reason));
      list.push(e);
    }
    mfs::create_directories(dir);
    std::string p = dir + "/status.json", tmp = dir + "/status.json.tmp";
    { std::ofstream f(tmp, std::ios::binary); f << out.dumps(1) << "\n"; }
    mfs::rename(tmp, p);
  }

private:
  static std::string cut300(const std::string &s) {
    size_t i = 0, k = 0;
    while(i < s.size() && k < 300) { unsigned char c = (unsigned char)s[i]; i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; k++; }
    return s.substr(0, std::min(i, s.size()));
  }

  static double dget(const Obj &e, const char *k) { return e.get(k)->num(); }
  static bool exits_wanted(const Obj &plan) { return !plan.get("targets")->list.empty() || !plan.get("stop")->is_none(); }

  std::string work_ticket(const std::string &tid, ManualTicket &t, const std::map<std::string, double> &prices, const std::string &today) {
    const Obj &tk = t.doc;
    Obj plan = t.plan;
    long long version = t.version;
    std::string product = tk.get("product")->text(), side = tk.get("side")->text();
    if(mfs::exists(tickets_dir + "/" + tid + ".cancel") && !t.requests.count("cancel")) {
      for(auto &o : open(tid)) cancel(o, "ticket cancelled");
      ledger.append("request_done", {{"ticket", Obj::str(tid)}, {"request", Obj::str("cancel")}});
      set_ticket(tid, "cancelled");
      return tid + " cancelled";
    }
    std::vector<std::string> changes;
    std::error_code ec;
    for(auto &e : mfs::directory_iterator(tickets_dir, ec)) {
      std::string n = e.path().filename().string();
      if(n.rfind(tid + ".change.", 0) == 0 && n.size() > 5 && n.substr(n.size() - 5) == ".json") changes.push_back(n);
    }
    std::stable_sort(changes.begin(), changes.end());       // glob order (by name) ...
    std::stable_sort(changes.begin(), changes.end(), [](const std::string &a, const std::string &b) { return m_change_no(a) < m_change_no(b); });   // ... then by number
    for(auto &name : changes) {
      if(t.requests.count(name)) continue;
      Obj doc;
      bool ok = true;
      try {
        std::ifstream in(tickets_dir + "/" + name);
        std::stringstream ss;
        ss << in.rdbuf();
        doc = py::loads(ss.str());
      } catch(...) { ok = false; }
      std::vector<std::string> why;
      Obj fresh;
      if(ok && doc.kind == Obj::DICT) { fresh = m_plan_of(doc); why = m_problems(tk, fresh); }
      else why = {"the change file is not a JSON object"};
      if(!why.empty()) ledger.append("change_refused", {{"ticket", Obj::str(tid)}, {"request", Obj::str(name)}, {"reason", Obj::str(m_join(why, "; "))}});
      else {
        for(auto &o : open(tid)) cancel(o, "ticket changed");
        version++;
        plan = fresh;
        ledger.append("changed", {{"ticket", Obj::str(tid)}, {"request", Obj::str(name)}, {"plan", plan}, {"version", Obj::integer(version)}});
        t.plan = plan; t.version = version;
      }
      ledger.append("request_done", {{"ticket", Obj::str(tid)}, {"request", Obj::str(name)}});
    }
    const Obj *du = tk.get("duration"), *cr = tk.get("created");
    std::string created = cr ? cr->pystr().substr(0, 10) : "";
    if(du && du->kind == Obj::STR && du->s == "day" && created < today) {
      for(auto &o : open(tid, side == "BUY" ? "entry" : "")) cancel(o, "day ticket ended");
      if(side == "SELL" || !exits_wanted(plan) || remaining(tid, product) <= DUST) {
        set_ticket(tid, "ended");
        return tid + " ended";
      }
    } else if(side == "BUY") place_entries(tid, t, product, plan, version);
    else place_sells(tid, t, product, plan, version);
    auto it = prices.find(product);
    bool have_last = it != prices.end();
    double last = have_last ? it->second : 0;
    if(side == "BUY") exits(tid, product, plan, version, have_last, last);
    else if(!plan.get("stop")->is_none() && have_last && last <= plan.get("stop")->num()) {
      double q = 0;
      bool any = false;
      for(auto &o : open(tid)) { q += o.get("base_size")->num() - or0(o.get("filled_qty")); any = true; }
      software_stop(tid, product, plan, version, last, any ? q : 0.0);
    }
    return finish(tid, t, product, side, plan, version);
  }

  std::vector<std::pair<std::string, double>> ladder(const std::string &tid, const Obj &plan, long long version, const std::string &side) {
    std::string purpose = side == "BUY" ? "entry" : "exit";
    double before = version > 1 ? filled(tid, purpose, version) : 0.0;
    std::vector<std::pair<std::string, double>> out;
    const auto &tr = plan.get("tranches")->list;
    for(size_t i = 0; i < tr.size(); i++) {
      double size = dget(tr[i], "size");
      if(before > DUST) {
        double cut = size < before ? size : before;      // min(before, size)
        size -= cut;
        before -= cut;
      }
      if(size > DUST) out.push_back({(side == "BUY" ? "b" : "s") + std::to_string(i + 1), size});
    }
    return out;
  }

  std::vector<std::pair<std::string, double>> pending(const std::string &tid, const ManualTicket &t, const Obj &plan, long long version, const std::string &side) {
    DayState st = ledger.state();
    std::vector<std::pair<std::string, double>> out;
    for(auto &ls : ladder(tid, plan, version, side))
      if(!st.order(m_cid(tid, ls.first, version)) && !t.refused_legs.count(ls.first + "v" + std::to_string(version))) out.push_back(ls);
    return out;
  }

  void place_entries(const std::string &tid, ManualTicket &t, const std::string &product, const Obj &plan, long long version) {
    auto pend = pending(tid, t, plan, version, "BUY");
    if(pend.empty()) return;
    if(kill && kill->tripped()) {
      if(!t.warned_kill) {
        ledger.append("held_by_kill", {{"ticket", Obj::str(tid)}, {"reason", Obj::str(kill->reason())}});
        t.warned_kill = true;
      }
      return;
    }
    std::string ot = plan.get("order_type")->text();
    for(auto &ls : pend) {
      size_t i = (size_t)std::stoi(ls.first.substr(1)) - 1;
      OrderIntent in;
      in.product = product; in.leg = ls.first; in.side = "BUY"; in.order_type = ot; in.base_size = ls.second;
      in.client_order_id = m_cid(tid, ls.first, version);
      if(ot == "LIMIT") in.limit_price = dget(plan.get("tranches")->list[i], "price");
      in.purpose = "entry";
      std::string over = live_limit_problem(in);
      if(!over.empty()) {
        std::string leg = ls.first + "v" + std::to_string(version);
        ledger.append("rejected", {{"ticket", Obj::str(tid)}, {"leg", Obj::str(leg)}, {"product", Obj::str(product)},
                                   {"code", Obj::str("LIVE_LIMIT")}, {"message", Obj::str(over)}});
        t.refused_legs.insert(leg);
        continue;
      }
      place(tid, &t, ls.first, version, in);
    }
  }

public:
  // live modes (S4): a manual BUY keeps live_max_orders_per_day (today's manual places) and live_max_total_exposure
  // (manual holdings + working manual buys + the CIP trader's, at cost) like the trader's own entries; '' when it does
  std::string live_limit_problem(const OrderIntent &in) {
    if(!limits) return "";
    DayState st = ledger.state();
    clock::Local l = clock::to_et(clock());
    char today[16];
    snprintf(today, sizeof(today), "%04d-%02u-%02u", l.year, l.month, l.day);
    long long placed_today = 0;
    for(auto &r : ledger.records)
      if(r.get("event")->text() == "placed" && r.get("time") && r.get("time")->text().rfind(today, 0) == 0) placed_today++;
    if(placed_today + 1 > limits->max_orders_per_day)
      return "would pass the live limit of " + std::to_string(limits->max_orders_per_day) + " orders today (live_max_orders_per_day)";
    double px = in.limit_price ? *in.limit_price : broker->cycle_price(in.product);
    if(!(px > 0)) return "";      // no price yet: the live broker refuses that buy itself (no price to check its cap)
    double cost = in.base_size * px;
    double in_use = st.exposure({}) + (other_exposure ? other_exposure() : 0.0);
    if(in_use + cost > limits->max_total_exposure + 0.01)
      return "would put " + py::f(in_use + cost, 2) + " in use, over the live limit " + py::f(limits->max_total_exposure, 2) + " (live_max_total_exposure)";
    return "";
  }

private:

  void place_sells(const std::string &tid, ManualTicket &t, const std::string &product, const Obj &plan, long long version) {
    auto pend = pending(tid, t, plan, version, "SELL");
    if(pend.empty()) return;
    DayState st = ledger.state();
    double held = 0;
    for(auto &h : st.held()) if(h.first == product) held = h.second->qty();
    double work = 0;
    bool any = false;
    for(Obj *o : st.open_orders(product)) if((*o)["side"].text() == "SELL") { work += (*o)["base_size"].num() - or0(o->get("filled_qty")); any = true; }
    double free = held - (any ? work : 0.0);
    std::string ot = plan.get("order_type")->text();
    for(auto &ls : pend) {
      size_t i = (size_t)std::stoi(ls.first.substr(1)) - 1;
      double size = ls.second;
      if(size > free * (1 + 1e-9) + DUST) {
        char b[256];
        snprintf(b, sizeof(b), "only %.8g %s bought by manual tickets is free to sell, not %.8g", free > 0.0 ? free : 0.0, product.c_str(), size);
        ledger.append("rejected", {{"ticket", Obj::str(tid)}, {"leg", Obj::str(ls.first + "v" + std::to_string(version))}, {"product", Obj::str(product)},
                                   {"code", Obj::str("NOT_MANUAL_COINS")}, {"message", Obj::str(b)}});
        t.refused_legs.insert(ls.first + "v" + std::to_string(version));
        continue;
      }
      OrderIntent in;
      in.product = product; in.leg = ls.first; in.side = "SELL"; in.order_type = ot; in.base_size = size;
      in.client_order_id = m_cid(tid, ls.first, version);
      if(ot == "LIMIT") in.limit_price = dget(plan.get("tranches")->list[i], "price");
      in.purpose = "exit";
      if(place(tid, &t, ls.first, version, in)) free -= size;
    }
  }

  void exits(const std::string &tid, const std::string &product, const Obj &plan, long long version, bool have_last, double last) {
    if(!exits_wanted(plan)) return;
    double rem = remaining(tid, product);
    if(rem <= DUST) return;
    const Obj &stop = *plan.get("stop");
    bool bracket = false;
    for(auto &o : open(tid, "exit")) if(o.get("order_type")->text() == "BRACKET") bracket = true;
    if(!stop.is_none() && have_last && last <= stop.num() && !bracket) {
      software_stop(tid, product, plan, version, last, rem);
      return;
    }
    const auto &tg = plan.get("targets")->list;
    if(tg.empty()) return;
    auto open_x = open(tid, "exit");
    double covered = 0;
    bool current = true;
    for(auto &o : open_x) {
      covered += o.get("base_size")->num() - or0(o.get("filled_qty"));
      if(m_pversion(o.get("client_order_id")->text()) != version) current = false;
    }
    if(!open_x.empty() && std::fabs(covered - rem) <= 1e-6 * rem && current) return;
    for(auto &o : open_x) cancel(o, "exits resized");
    sync();
    if(!open(tid, "exit").empty()) return;
    rem = remaining(tid, product);
    DayState st = ledger.state();
    long long xv = 0;
    for(auto &op : st.orders)
      if(m_ticket_of(op.first) == tid && op.second.get("leg")->text().rfind("x", 0) == 0) xv = std::max(xv, m_xversion(op.first));
    xv += 1;
    double left = rem;
    std::string otype = stop.is_none() ? "LIMIT" : "BRACKET";
    for(size_t j = 0; j < tg.size(); j++) {
      if(left <= DUST) break;
      double ts = dget(tg[j], "size");
      double size = j + 1 < tg.size() ? (left < ts ? left : ts) : left;      // min(tg size, left): the first when equal
      std::string leg = "x" + std::to_string(j + 1);
      OrderIntent in;
      in.product = product; in.leg = leg; in.side = "SELL"; in.order_type = otype; in.base_size = size;
      in.client_order_id = m_cid(tid, leg, version) + "x" + std::to_string(xv);
      in.limit_price = dget(tg[j], "price");
      if(otype == "BRACKET") in.stop_price = stop.num();
      in.purpose = "exit";
      if(place(tid, nullptr, leg, version, in)) left -= size;
    }
  }

  void software_stop(const std::string &tid, const std::string &product, const Obj &plan, long long version, double last, double qty) {
    if(qty <= DUST) return;
    for(auto &o : open(tid)) if(o.get("leg")->text() == "st") return;
    for(auto &o : open(tid)) cancel(o, "stop hit at " + py::repr(last));
    sync();
    if(!open(tid).empty()) return;
    DayState st = ledger.state();
    long long n = 1;
    for(auto &op : st.orders) if(m_ticket_of(op.first) == tid && op.second.get("leg")->text() == "st") n++;
    ledger.append("stopped", {{"ticket", Obj::str(tid)}, {"product", Obj::str(product)}, {"price", Obj::number(last)}, {"stop", *plan.get("stop")}});
    OrderIntent in;
    in.product = product; in.leg = "st"; in.side = "SELL"; in.order_type = "MARKET"; in.base_size = qty;
    in.client_order_id = m_cid(tid, "st", version) + "s" + std::to_string(n);
    in.purpose = "exit";
    place(tid, nullptr, "st", version, in);
  }

  std::string finish(const std::string &tid, const ManualTicket &t, const std::string &product, const std::string &side, const Obj &plan, long long version) {
    if(!open(tid).empty() || !pending(tid, t, plan, version, side).empty()) return "";
    if(side == "BUY" && exits_wanted(plan) && remaining(tid, product) > DUST) return "";
    DayState st = ledger.state();
    bool any = false;
    for(auto &op : st.orders) if(m_ticket_of(op.first) == tid) any = true;
    if(!any) {
      set_ticket(tid, "refused", {{"reason", Obj::str("no order could be placed (the rejected lines say why)")}});
      return tid + " refused";
    }
    set_ticket(tid, "done");
    return tid + " done";
  }

  // ---- numbers of one ticket ----
  std::vector<Obj> open(const std::string &tid, const std::string &purpose = "") {
    DayState st = ledger.state();
    std::vector<Obj> out;
    for(Obj *o : st.open_orders("", purpose)) if(m_ticket_of((*o)["client_order_id"].text()) == tid) out.push_back(*o);
    return out;
  }
  double filled(const std::string &tid, const std::string &purpose, long long below = -1) const {
    DayState st = ledger.state();
    double s = 0.0;
    for(auto &op : st.orders) {
      const Obj &o = op.second;
      if(m_ticket_of(op.first) == tid && o.get("purpose")->text() == purpose && (below < 0 || m_pversion(op.first) < below))
        s += or0(o.get("filled_qty"));
    }
    return s;
  }
  double remaining(const std::string &tid, const std::string &product) const {
    DayState st = ledger.state();
    double h = 0;
    for(auto &x : st.held()) if(x.first == product) h = x.second->qty();
    double own = filled(tid, "entry") - filled(tid, "exit");
    double m = own < h ? own : h;          // min(own, held)
    return m > 0.0 ? m : 0.0;              // max(0.0, m)
  }

  // ---- broker calls, each recorded ----
  bool place(const std::string &tid, ManualTicket *t, const std::string &leg, long long version, const OrderIntent &raw) {
    OrderIntent in = broker->normalize(raw);
    if(in.base_size <= DUST) return false;
    Obj res;
    try { res = broker->place(in.record()); }
    catch(const BrokerError &e) {
      if(e.error_class != "reject") throw;
      ledger.append("rejected", {{"ticket", Obj::str(tid)}, {"leg", Obj::str(leg + "v" + std::to_string(version))}, {"product", Obj::str(in.product)},
                                 {"code", e.code.empty() ? Obj::none() : Obj::str(e.code)}, {"message", Obj::str(cut300(e.what()))}});
      if(t) t->refused_legs.insert(leg + "v" + std::to_string(version));
      return false;
    }
    const Obj *oid = res.get("order_id");
    ledger.append("placed", {{"ticket", Obj::str(tid)}, {"intent", in.record()}, {"order_id", oid ? *oid : Obj::none()}, {"version", Obj::integer(version)}});
    sync();
    return true;
  }

  void cancel(const Obj &order, const std::string &reason) {
    std::string cid = order.get("client_order_id")->text();
    broker->cancel(cid);
    ledger.append("cancel_requested", {{"ticket", Obj::str(m_ticket_of(cid))}, {"client_order_id", Obj::str(cid)}, {"product", *order.get("product")},
                                       {"reason", Obj::str(reason)}});
    Obj d;
    if(broker->order(cid, d) && d["status"].text() != order.get("status")->text()) {
      std::vector<std::pair<std::string, Obj>> data = {{"client_order_id", Obj::str(cid)}, {"product", *order.get("product")}};
      for(auto &kv : d.dict) data.push_back(kv);
      ledger.append("status", data);
    }
  }

  void sync() {
    DayState st = ledger.state();
    for(Obj *o : st.open_orders()) {
      Obj d;
      if(!broker->order((*o)["client_order_id"].text(), d)) continue;
      double dq = or0(d.get("filled_qty")), oq = or0(o->get("filled_qty"));
      if(d["status"].text() != (*o)["status"].text() || dq != oq) {
        std::vector<std::pair<std::string, Obj>> data = {{"client_order_id", (*o)["client_order_id"]}, {"product", (*o)["product"]}};
        for(auto &kv : d.dict) data.push_back(kv);
        ledger.append("status", data);
      }
    }
  }

  void set_ticket(const std::string &tid, const std::string &status, const std::vector<std::pair<std::string, Obj>> &data = {}) {
    std::vector<std::pair<std::string, Obj>> d = {{"ticket", Obj::str(tid)}, {"status", Obj::str(status)}};
    for(auto &kv : data) d.push_back(kv);
    ledger.append("ticket", d);
  }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_MANUAL_H__
