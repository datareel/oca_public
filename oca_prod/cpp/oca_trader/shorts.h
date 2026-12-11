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
// shorts.h: the short trader (oca_public python/oca_trader/shorts.py's twin): CIP's SHORT WATCH candidates traded
// as Coinbase futures shorts on the virtual futures broker. Plans need a futures contract and a stop well inside the
// liquidation; entry is a SELL_STOP at the plan's Entry (the 24 hour low), exit a BUY_BRACKET at its Stop and
// Target_1, prices scaled from spot to the contract and put on its tick; size is the smaller of the risk and the
// margin limits in whole contracts; gates: the entry window, short_max_positions, one short per coin per day,
// short_max_daily_loss, the kill switch; at flatten_at every short is bought back. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_SHORTS_H__
#define __OCA_TRADER_SHORTS_H__

#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "futures.h"
#include "trader.h"

namespace oca {
namespace trader {

// Python's float a // b (CPython float_floor_div)
inline double py_floordiv(double vx, double wx) {
  double mod = std::fmod(vx, wx), div = (vx - mod) / wx;
  if(mod) { if((wx < 0) != (mod < 0)) { mod += wx; div -= 1.0; } }
  double fd;
  if(div) { fd = std::floor(div); if(div - fd > 0.5) fd += 1.0; }
  else fd = std::copysign(0.0, vx / wx);
  return fd;
}

inline double tick(double price, double inc, bool down) {
  if(!inc || inc != inc) return price;
  double q = price / inc;
  double n = down ? std::floor(q + 1e-9) : std::ceil(q - 1e-9);
  return py::round(n * inc, 10);
}

struct ShortPlan { Obj rec; std::string spot, product; double score; };

inline void short_plans(const std::vector<Obj> &candidates, const std::vector<Obj> &futures, const TradeSettings &s, int64_t now,
                        std::vector<ShortPlan> &out, std::vector<std::pair<std::string, std::string>> &refused) {
  for(auto &r : candidates) {
    if(text(r, "Action") != "SHORT WATCH" || text(r, "Side") != "Short") continue;
    std::string pid = r.get("Product") ? r.get("Product")->pystr() : "None";
    opt sc = num(r, "CIP_Score");
    double score = sc && *sc ? *sc : 0;
    if(score < s.short_min_score) { refused.push_back({pid, "CIP score " + pyfmt("%.0f", score) + " under " + pyfmt("%.0f", s.short_min_score)}); continue; }
    const Obj *f = contract_for(pid, futures, now);
    if(!f) { refused.push_back({pid, "no Coinbase futures contract"}); continue; }
    opt entry = num(r, "Entry"), stop = num(r, "Stop"), target = num(r, "Target_1"), spot = num(r, "Close");
    if(!entry || !stop || !target || !spot || !(*target < *entry && *entry < *stop)) { refused.push_back({pid, "no usable short levels"}); continue; }
    double fp = f_or0(*f, "price");
    double ratio = (fp ? fp : *spot) / *spot;
    double inc = fnum(*f, "price_increment");
    double e = tick(*entry * ratio, inc, true), st = tick(*stop * ratio, inc, false), t = tick(*target * ratio, inc, true);
    if(!stop_ok(e, st, *f)) { refused.push_back({pid, "stop " + pyfmt("%.4g", st) + " beyond half the way to liquidation " + pyfmt("%.4g", liquidation(e, *f))}); continue; }
    double cs = f_or0(*f, "contract_size");
    double per = (st - e) * cs, fee_per = 2 * e * cs * s.futures_fee_pct / 100;
    long long n_risk = per > 0 ? (long long)py_floordiv(s.short_risk_per_trade, per + fee_per) : 0;
    double m1 = fx_margin(1, e, *f);
    long long n_margin = (long long)py_floordiv(s.short_max_margin, m1 ? m1 : INFINITY);
    long long n = n_margin < n_risk ? n_margin : n_risk;
    double mn = f_or0(*f, "base_min_size");
    if(n < (mn ? mn : 1)) { refused.push_back({pid, "one contract risks more than " + pyfmt("%.0f", s.short_risk_per_trade) + " or needs more margin"}); continue; }
    Obj p = Obj::new_dict();
    p.set("spot", Obj::str(pid)); p.set("product", *f->get("product_id")); p.set("contracts", Obj::integer(n));
    p.set("trigger", Obj::number(e)); p.set("stop", Obj::number(st)); p.set("target", Obj::number(t));
    p.set("score", sc && *sc ? Obj::number(score) : Obj::integer(0));
    p.set("margin", Obj::number(py::round(fx_margin(n, e, *f), 2))); p.set("liquidation", Obj::number(liquidation(e, *f)));
    const Obj *perp = f->get("perpetual");
    p.set("perpetual", Obj::boolean(perp && perp->truthy()));
    out.push_back({p, pid, f->get("product_id")->text(), score});
  }
  std::stable_sort(out.begin(), out.end(), [](const ShortPlan &a, const ShortPlan &b) { return -a.score < -b.score; });
}

class ShortTrader {
public:
  TradeSettings s;
  TradePaths tp;
  VirtualFuturesBroker &broker;
  std::function<int64_t()> clock;
  BarsLoader bars;
  int64_t now, day;
  std::string dir, ledger_path;

  ShortTrader(const TradeSettings &st, const TradePaths &p, VirtualFuturesBroker &b, std::function<int64_t()> c, BarsLoader bl)
      : s(st), tp(p), broker(b), clock(c), bars(std::move(bl)), now(c()), day(clock::oca_day(c())) {
    dir = tp.root() + "/coinbase/virtual_futures";
    ledger_path = dir + "/" + clock::day_string(day) + ".jsonl";
  }

  void log(const std::string &event, const std::vector<std::pair<std::string, Obj>> &kw = {}) {
    fs::create_directories(dir);
    Obj r = Obj::new_dict();
    r.set("time", Obj::str(Ledger::iso_et(now))); r.set("event", Obj::str(event));
    for(auto &k : kw) r.set(k.first, k.second);
    std::ofstream f(ledger_path, std::ios::app | std::ios::binary);
    f << r.dumps() << "\n";
  }

  std::vector<Obj> records() {
    std::vector<Obj> out;
    std::ifstream in(ledger_path);
    std::string line;
    while(std::getline(in, line)) if(line.find_first_not_of(" \t\r") != std::string::npos) out.push_back(py::loads(line));
    return out;
  }

  std::string ymd() const {
    int y; unsigned m, d;
    clock::civil_from_days(day, y, m, d);
    char b[16];
    snprintf(b, sizeof(b), "%02d%02u%02u", y % 100, m, d);
    return b;
  }

  void update(const std::vector<std::string> &products) {
    std::vector<std::pair<std::string, Bars>> out;
    for(auto &p : products) {
      Bars b;
      try { b = bars(p); }
      catch(const std::exception &e) { std::string w = e.what(); log("no_bars", {{"product", Obj::str(p)}, {"why", Obj::str(w.substr(0, 200))}}); continue; }
      if(b.size()) out.push_back({p, b});
    }
    broker.update(out);
  }

  // short_cooldown_days (11/30: ZEC shorted and stopped 11/24, 11/25, 11/26): the contracts closed at their stop today
  // or on the short_cooldown_days OCA days before (the day ledgers of this book)
  std::set<std::string> stopped_recently() {
    std::set<std::string> out;
    for(long long k = 0; k <= s.short_cooldown_days && s.short_cooldown_days > 0; k++) {
      std::ifstream in(dir + "/" + clock::day_string(day - k) + ".jsonl");
      std::string line;
      while(std::getline(in, line)) {
        if(line.find("\"closed\"") == std::string::npos) continue;
        Obj r;
        try { r = py::loads(line); } catch(...) { continue; }
        const Obj *ev = r.get("event"), *how = r.get("how"), *pr = r.get("product");
        if(ev && ev->text() == "closed" && how && how->text() == "stop" && pr) out.insert(pr->text());
      }
    }
    return out;
  }

  double day_pnl() {
    double start = broker.state["cash"].num();
    for(auto &r : records()) if(r.get("event")->text() == "start_of_day") { start = r.get("cash")->num(); break; }
    double open_pnl = 0.0;
    for(auto &pp : broker.positions()) {
      Obj &pos = *pp.second;
      const Obj *l = broker.state["last"].get(pp.first);
      double last = l && l->get("price") && l->get("price")->truthy() ? l->get("price")->num() : pos["entry"].num();
      double size = f_or0(broker.fact(pp.first), "contract_size");
      open_pnl += (pos["entry"].num() - last) * (double)-pos["contracts"].i * size;
    }
    return broker.state["cash"].num() - start + open_pnl;
  }

  std::string cycle(const std::vector<Obj> &plan_rows, const std::vector<Obj> &futures) {
    if(records().empty()) log("start_of_day", {{"cash", broker.state["cash"]}});
    std::set<std::string> products;      // sorted (Python iterates a set here: its order is not fixed)
    for(auto &p : broker.state["orders"].dict) if(p.second["status"].text() == "OPEN") products.insert(p.second["product"].text());
    for(auto &p : broker.positions()) products.insert(p.first);
    update(std::vector<std::string>(products.begin(), products.end()));
    int minute = clock::to_et(now).minute_of_day();
    if(minute >= clock::parse_hhmm(s.flatten_at)) return flatten();
    std::vector<std::string> cids;
    for(auto &p : broker.state["orders"].dict) cids.push_back(p.first);
    for(auto &cid : cids) {
      Obj o = *broker.state["orders"].getp(cid);
      const Obj *xp = o.get("exit_placed");
      if(o["kind"].text() == "SELL_STOP" && o["status"].text() == "FILLED" && !(xp && xp->truthy())) {
        std::string bx = cid;
        size_t at = bx.find("-se");
        while(at != std::string::npos) { bx.replace(at, 3, "-bx"); at = bx.find("-se", at + 3); }
        Obj req = Obj::new_dict();
        req.set("client_order_id", Obj::str(bx)); req.set("product", o["product"]); req.set("kind", Obj::str("BUY_BRACKET"));
        req.set("contracts", o["filled"]); req.set("stop", o["stop"]); req.set("target", o["target"]);
        // short_reanchor_exit (11/30): an entry filled away from its trigger (a gap through it) moves the stop and the
        // target by the same amount, so the bracket keeps the plan's distances (SUP 11/20 filled under its own target)
        double shift = o["avg"].num() - o["trigger"].num();
        if(s.short_reanchor_exit && o["avg"].truthy() && std::fabs(shift) > 1e-12) {
          double inc = fnum(broker.fact(o["product"].text()), "price_increment");
          req.set("stop", Obj::number(tick(o["stop"].num() + shift, inc, false)));
          req.set("target", Obj::number(tick(o["target"].num() + shift, inc, true)));
        }
        Obj ex = broker.place(req);
        broker.state["orders"].getp(cid)->set("exit_placed", ex["client_order_id"]);
        log("entry_filled", {{"product", o["product"]}, {"client_order_id", Obj::str(cid)}, {"contracts", o["filled"]}, {"price", o["avg"]},
                             {"fee", Obj::number(py::round(o["fee"].num(), 6))}});
        log("exit_placed", {{"product", o["product"]}, {"contracts", o["filled"]}, {"stop", *req.get("stop")}, {"target", *req.get("target")}});
      }
    }
    for(auto &p : broker.state["orders"].dict) {
      Obj &o = p.second;
      std::string st = o["status"].text(), kind = o["kind"].text();
      const Obj *lg = o.get("logged");
      if((st == "FILLED" || st == "LIQUIDATED") && (kind == "BUY_BRACKET" || kind == "LIQUIDATION") && !(lg && lg->truthy())) {
        o.set("logged", Obj::boolean(true));
        const Obj *ex = o.get("exit");
        std::string how = ex && ex->truthy() ? ex->text() : st;
        if(!(ex && ex->truthy())) for(auto &c : how) c = (char)tolower((unsigned char)c);
        const Obj *pn = o.get("pnl");
        log("closed", {{"product", o["product"]}, {"how", Obj::str(how)}, {"price", o["avg"]},
                       {"pnl", Obj::number(py::round(pn ? pn->num() : 0.0, 2))}, {"fee", Obj::number(py::round(o["fee"].num(), 2))}});
      }
    }
    broker.save();
    std::vector<std::string> notes;
    if(fs::exists(tp.kill_file())) return "kill switch: no new shorts";
    if(!(clock::parse_hhmm(s.entry_start) <= minute && minute < clock::parse_hhmm(s.entry_end)))
      return "outside the entry window; " + std::to_string(broker.positions().size()) + " shorts open";
    if(day_pnl() <= -s.short_max_daily_loss) {
      log("daily_loss", {{"pnl", Obj::number(py::round(day_pnl(), 2))}});
      return "short daily loss reached: no new shorts";
    }
    std::vector<ShortPlan> plist;
    std::vector<std::pair<std::string, std::string>> refused;
    short_plans(plan_rows, futures, s, now, plist, refused);
    std::set<std::string> done_today, working;
    for(auto &r : records()) if(r.get("event")->text() == "entry_placed") done_today.insert(r.get("spot")->text());
    for(auto &p : broker.state["orders"].dict)
      if(p.second["status"].text() == "OPEN" && p.second["kind"].text() == "SELL_STOP") working.insert(p.second["product"].text());
    for(auto &rf : refused) if(!done_today.count(rf.first)) log("refused", {{"product", Obj::str(rf.first)}, {"why", Obj::str(rf.second)}});
    std::set<std::string> cooling = stopped_recently();
    for(auto &p : plist) {
      if(done_today.count(p.spot) || working.count(p.product)) continue;
      if(cooling.count(p.product)) {
        log("refused", {{"product", Obj::str(p.spot)}, {"why", Obj::str("stopped out in the last " + std::to_string(s.short_cooldown_days) + " day(s): short cooldown")}});
        continue;
      }
      if(broker.positions().size() + working.size() >= (size_t)s.short_max_positions) break;
      std::string cid = "ocaf" + ymd() + p.spot.substr(0, p.spot.find('-')) + "-se";
      Obj req = Obj::new_dict();
      req.set("client_order_id", Obj::str(cid)); req.set("product", Obj::str(p.product)); req.set("kind", Obj::str("SELL_STOP"));
      req.set("contracts", *p.rec.get("contracts")); req.set("trigger", *p.rec.get("trigger")); req.set("stop", *p.rec.get("stop"));
      req.set("target", *p.rec.get("target"));
      try { broker.place(req); }
      catch(const BrokerError &e) {
        log("rejected", {{"product", Obj::str(p.spot)}, {"code", Obj::str(e.code)}, {"why", Obj::str(e.what())}});
        continue;
      }
      working.insert(p.product);
      log("entry_placed", p.rec.dict);
      notes.push_back(p.spot + " " + std::to_string(p.rec.get("contracts")->i) + " x " + p.product + " at " + pyfmt("%g", p.rec.get("trigger")->num()));
    }
    if(notes.empty()) return "no new shorts; " + std::to_string(broker.positions().size()) + " open";
    std::string j;
    for(size_t k = 0; k < notes.size(); k++) j += (k ? ", " : "") + notes[k];
    return "short entries: " + j;
  }

  std::string flatten() {
    std::vector<std::string> cids;
    for(auto &p : broker.state["orders"].dict) cids.push_back(p.first);
    for(auto &cid : cids) if((*broker.state["orders"].getp(cid))["status"].text() == "OPEN") broker.cancel(cid);
    Obj sold = Obj::new_list();
    std::vector<std::string> st;
    std::vector<std::pair<std::string, long long>> pos;
    for(auto &p : broker.positions()) pos.push_back({p.first, (*p.second)["contracts"].i});
    for(auto &p : pos) {
      Obj req = Obj::new_dict();
      req.set("client_order_id", Obj::str("ocaf" + ymd() + "-flat-" + p.first)); req.set("product", Obj::str(p.first));
      req.set("kind", Obj::str("BUY_MARKET")); req.set("contracts", Obj::integer(-p.second));
      Obj o = broker.place(req);
      std::string t = p.first + " " + std::to_string(o["filled"].i) + " at " + o["avg"].pystr();
      sold.push(Obj::str(t));
      st.push_back(t);
      const Obj *pn = o.get("pnl");
      log("closed", {{"product", Obj::str(p.first)}, {"how", Obj::str("flatten")}, {"price", o["avg"]},
                     {"pnl", Obj::number(py::round(pn ? pn->num() : 0.0, 2))}, {"fee", Obj::number(py::round(o["fee"].num(), 2))}});
    }
    log("flattened", {{"bought_back", sold}});
    std::string j;
    for(size_t k = 0; k < st.size(); k++) j += (k ? ", " : "") + st[k];
    return "flatten: " + (st.empty() ? std::string("nothing short") : j) + "; day P&L " + pyfmt("%.2f", day_pnl());
  }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_SHORTS_H__
