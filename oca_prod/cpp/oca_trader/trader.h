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
// trader.h: the trader cycle (oca_public python/oca_trader/trader.py's twin, the same ledger lines): read the day
// trade plan, refresh the 5 minute reads, update the account, sync our orders, place exits for what we hold, enter
// new positions inside each coin's peak hours, and flatten at 23:55 ET. One cycle per call (every 5 minutes,
// 24/7). All state lives in the day's ledger, so a crash or a re-run picks up where it left off, and the
// deterministic client_order_ids stop duplicate orders. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_TRADER_H__
#define __OCA_TRADER_TRADER_H__

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "agbrf.h"
#include "human.h"
#include "ledger.h"
#include "manual.h"
#include "entry_gates.h"
#include "early_signals.h"
#include "similar.h"
#include "../oca_cores/agent.h"
#include "peak_layer.h"
#include "planner.h"
#include "regression_apply.h"
#include "py_fmt.h"
#include "pyobj.h"
#include "trade_settings.h"
#include "virtual_broker.h"

namespace oca {
namespace trader {

// ---- pd.read_csv(path).to_dict('records') of the plan file ----
inline std::vector<std::vector<std::string>> csv_rows(const std::string &text, std::vector<std::vector<bool>> *quoted = nullptr) {
  std::vector<std::vector<std::string>> rows;
  std::vector<std::string> row;
  std::vector<bool> qrow;
  std::string cell;
  bool inq = false, was_q = false, any = false;
  for(size_t i = 0; i < text.size(); i++) {
    char c = text[i];
    if(inq) {
      if(c == '"') { if(i + 1 < text.size() && text[i + 1] == '"') { cell += '"'; i++; } else inq = false; }
      else cell += c;
      continue;
    }
    if(c == '"') { inq = true; was_q = true; any = true; continue; }
    if(c == ',') { row.push_back(cell); qrow.push_back(was_q); cell.clear(); was_q = false; any = true; continue; }
    if(c == '\n' || c == '\r') {
      if(c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') i++;
      if(any || !cell.empty()) { row.push_back(cell); qrow.push_back(was_q); rows.push_back(row); if(quoted) quoted->push_back(qrow); }
      row.clear(); qrow.clear(); cell.clear(); was_q = false; any = false;
      continue;
    }
    cell += c;
    any = true;
  }
  if(any || !cell.empty()) { row.push_back(cell); qrow.push_back(was_q); rows.push_back(row); if(quoted) quoted->push_back(qrow); }
  return rows;
}

inline bool parse_int(const std::string &s, long long &v) {
  if(s.empty()) return false;
  size_t i = s[0] == '-' || s[0] == '+' ? 1 : 0;
  if(i >= s.size()) return false;
  for(size_t k = i; k < s.size(); k++) if(!isdigit((unsigned char)s[k])) return false;
  try { v = std::stoll(s); } catch(...) { return false; }
  return true;
}
inline bool parse_float(const std::string &s, double &v) {
  if(s.empty()) return false;
  char *end = nullptr;
  v = strtod(s.c_str(), &end);
  if(end && *end == 0) return true;
  std::string l = s;
  for(auto &c : l) c = (char)tolower((unsigned char)c);
  if(l == "nan") { v = NaN; return true; }
  if(l == "inf" || l == "+inf" || l == "infinity") { v = INFINITY; return true; }
  if(l == "-inf" || l == "-infinity") { v = -INFINITY; return true; }
  return false;
}

// pd.read_csv(path).to_dict('records'): each column's type as pandas infers it (int, float with NaN, bool, str)
inline std::vector<Obj> read_csv_records(const std::string &path, bool need_product = false) {
  std::ifstream in(path);
  if(!in) return {};
  std::stringstream ss;
  ss << in.rdbuf();
  auto rows = csv_rows(ss.str());
  if(rows.empty()) return {};
  std::vector<std::string> cols = rows[0];
  if(need_product && std::find(cols.begin(), cols.end(), "Product") == cols.end()) return {};
  size_t nr = rows.size() - 1, nc = cols.size();
  std::vector<Obj> out(nr, Obj::new_dict());
  static const std::set<std::string> na = {"", "#N/A", "#N/A N/A", "#NA", "-1.#IND", "-1.#QNAN", "-NaN", "-nan", "1.#IND", "1.#QNAN",
                                           "<NA>", "N/A", "NA", "NULL", "NaN", "None", "n/a", "nan", "null"};
  for(size_t c = 0; c < nc; c++) {
    bool all_int = true, all_num = true, all_bool = true, any_missing = false, any_value = false;
    for(size_t r = 0; r < nr; r++) {
      std::string v = c < rows[r + 1].size() ? rows[r + 1][c] : "";
      if(na.count(v)) { any_missing = true; continue; }
      any_value = true;
      long long iv; double dv;
      if(!parse_int(v, iv)) all_int = false;
      if(!parse_float(v, dv)) all_num = false;
      if(!(v == "True" || v == "False" || v == "TRUE" || v == "FALSE" || v == "true" || v == "false")) all_bool = false;
    }
    for(size_t r = 0; r < nr; r++) {
      std::string v = c < rows[r + 1].size() ? rows[r + 1][c] : "";
      Obj val;
      if(na.count(v)) val = Obj::number(NaN);
      else if(any_value && all_int && !any_missing) { long long iv; parse_int(v, iv); val = Obj::integer(iv); }
      else if(any_value && all_num) { double dv; parse_float(v, dv); val = Obj::number(dv); }
      else if(any_value && all_bool) val = Obj::boolean(v == "True" || v == "TRUE" || v == "true");
      else val = Obj::str(v);
      out[r].set(cols[c], val);
    }
  }
  return out;
}

inline std::vector<Obj> read_plan(const std::string &path) {
  std::vector<Obj> out = read_csv_records(path, true);
  if(out.empty()) return out;
  std::stable_sort(out.begin(), out.end(), [](const Obj &a, const Obj &b) {
    const Obj *x = a.get("DT_Rank"), *y = b.get("DT_Rank");
    if(!x || !y) return false;
    double p = x->num(), q = y->num();
    if(p != p) return false;
    if(q != q) return true;
    return p < q;
  });
  for(auto &r : out) {
    std::string p = r["Product"].pystr();
    while(!p.empty() && isspace((unsigned char)p.back())) p.pop_back();
    while(!p.empty() && isspace((unsigned char)p.front())) p.erase(0, 1);
    for(auto &ch : p) ch = (char)toupper((unsigned char)ch);
    r.set("Product", Obj::str(p));
  }
  return out;
}

inline const std::vector<std::string> &LEVEL_KEYS() {
  static const std::vector<std::string> v = {"Buy_Start", "Add_Price", "Stop_Exit", "Average_Entry", "Sell_Target_1", "Sell_Target_2",
                                             "Sell_Target_3", "Sell_Target_4", "Reward_Risk", "Direction", "Collapse_Risk", "Size_Factor"};
  return v;
}
inline const std::set<std::string> &READ_KEYS() {
  static const std::set<std::string> s = {"Entry_Style", "Intraday_Trend", "Higher_Low", "Intraday_Last", "Daily_Trend", "Collapse_Risk",
                                          "Day_Trade_Score", "Entry_Window", "Market_Character"};
  return s;
}

inline Obj reads_of(const Obj &row) {        // _reads(row): the read keys in the row's order, NaN as None
  Obj o = Obj::new_dict();
  for(auto &kv : row.dict)
    if(READ_KEYS().count(kv.first)) o.set(kv.first, kv.second.is_nan() ? Obj::none() : kv.second);
  return o;
}

using BarsLoader = std::function<Bars(const std::string &product)>;    // throws when there are no fresh bars

class Trader {
public:
  std::string mode;
  TradeSettings settings;
  TradePaths paths;
  Broker *broker;
  std::string plan_file;
  BarsLoader bars_loader;
  std::function<int64_t()> clock;
  int64_t now;
  int64_t day;                       // the US Eastern day of `now` (local days since 1970-01-01)
  Ledger ledger;
  KillSwitch kill;
  ManualTrader manual;               // a person's tickets, worked after each cycle (manual.h)
  Obj controls = human::load_controls("", "");   // today's human controls (human.h), read each cycle
  std::function<void(int)> sleep_fn;
  double round_trip_fee;
  bool have_hist = false;
  History hist;
  std::function<void(const std::string &)> log = [](const std::string &m) { std::cerr << "oca_trader: " << m << "\n"; };

  Trader(const std::string &m, const TradeSettings &s, const TradePaths &p, Broker *b, const std::string &plan, BarsLoader bl,
         std::function<int64_t()> c, std::function<void(int)> sl = nullptr)
      : mode(m), settings(s), paths(p), broker(b), plan_file(plan), bars_loader(std::move(bl)), clock(c), now(c()),
        day(clock::oca_day(now)), ledger(p.ledger_file(m, clock::day_string(clock::oca_day(now))), c), kill{p.kill_file(), p.live_kill_file(m)},
        manual(m, p, b, c, bars_loader, &kill), sleep_fn(sl ? sl : [](int sec) { sleep(sec); }), round_trip_fee(s.maker_fee_pct + s.taker_fee_pct) {
    // real money: manual buys count against the live limits too (review 11/21 S4); virtual / paper stay as before
    if(m == "live" || m == "live_preview") {
      manual.limits = &settings;
      manual.other_exposure = [this]() { DayState st = ledger.state(); return st.exposure({}); };
    }
  }

  std::string day_str() const { return clock::day_string(day); }

  // ---- commands ----
  // one cycle, then the manual tickets (manual.h: 24/7, never flattened); the trader's summary line
  std::string cycle() {
    std::string out = trader_cycle();
    work_manual();
    return out;
  }

  // the manual tickets: a broker error there is the manual ledger's, never the trader's error streak
  std::string work_manual() {
    try { return manual.work(); }
    catch(const BrokerError &e) {
      std::string m = e.what();
      manual.ledger.append("error", {{"message", Obj::str(cut300(m))}, {"code", e.code.empty() ? Obj::none() : Obj::str(e.code)}});
      return std::string("manual: broker error ") + e.what();
    }
  }

  std::string trader_cycle() {
    apply_peak_layer();
    apply_agent_policy();
    if(at_or_after(now, settings.flatten_at)) {
      DayState st = ledger.state();
      if(st.flattened && st.held().empty() && st.open_orders().empty()) return "after the flatten: the next trading day starts at midnight ET";
      return flatten();
    }
    if(at_or_after(now, settings.manage_end)) return "after the manage window: waiting for the " + settings.flatten_at + " flatten";
    try { return cycle_(); }
    catch(const BrokerError &e) { return broker_error(e); }
  }

  std::string flatten(const std::string &reason = "end of day") {
    try {
      DayState st = ledger.state();
      std::set<std::string> ps;
      for(auto &h : st.held()) ps.insert(h.first);
      for(Obj *o : st.open_orders()) ps.insert((*o)["product"].text());
      for(auto &p : unknown_place_products()) ps.insert(p);
      if(!ps.empty()) broker->update(load_bars(std::vector<std::string>(ps.begin(), ps.end())));
      adopt_unknown_places();
      sync();
      { DayState s2 = ledger.state(); for(Obj *o : s2.open_orders()) if((*o)["purpose"].text() != "flatten") cancel(*o, reason); }
      for(int k = 0; k < 5; k++) {
        sync();
        DayState s3 = ledger.state();
        bool left = false;
        for(Obj *o : s3.open_orders()) if((*o)["purpose"].text() != "flatten") left = true;
        if(!left) break;
        sleep_fn(2);
      }
      st = ledger.state();
      Obj sold = Obj::new_list();
      std::vector<std::string> sold_text;
      for(auto &h : st.held()) {
        if(!st.open_orders(h.first, "flatten").empty()) continue;
        long long version = 1;
        for(auto &p : st.orders) if(p.second.get("product")->text() == h.first && p.second.get("purpose")->text() == "flatten") version++;
        place(flatten_intent(h.first, h.second->qty(), day, version));
        std::string t = h.first + " " + py::g(h.second->qty(), 8);
        sold.push(Obj::str(t));
        sold_text.push_back(t);
      }
      ledger.append("flattened", {{"reason", Obj::str(reason)}, {"sold", sold}});
      st = ledger.state();
      std::string j;
      for(size_t k = 0; k < sold_text.size(); k++) j += (k ? ", " : "") + sold_text[k];
      return "flatten (" + reason + "): " + (sold_text.empty() ? std::string("nothing held") : j) + "; day P&L " + py::f(st.day_pnl(), 2) +
             " (fees " + py::f(st.fees(), 2) + ")";
    } catch(const BrokerError &e) { return broker_error(e); }
  }

  std::string trip(const std::string &reason, bool flat = false) {
    kill.trip(reason, now);
    ledger.append("kill", {{"reason", Obj::str(reason)}});
    log("KILL SWITCH: " + reason);
    if(flat) return flatten("kill: " + reason);
    try {
      DayState st = ledger.state();
      for(Obj *o : st.open_orders("", "entry")) cancel(*o, "kill switch");
    } catch(const BrokerError &e) {
      ledger.append("error", {{"message", Obj::str(e.what())}, {"status", e.status}, {"code", Obj::str(e.code)}});
      return "kill switch tripped: " + reason + "; cancelling entries failed: " + e.what();
    }
    return "kill switch tripped: " + reason;
  }

  bool goal_plan(DayState &st, const std::map<std::string, double> &prices, GoalPlan &gp, bool record = true) {
    if(!settings.goal_enabled) return false;
    if(!have_hist) { hist = fold(ledger_day_pnls(paths.mode_dir(mode), day), day, settings); have_hist = true; }
    std::set<std::string> entries;
    for(auto &h : st.holdings) if(h.second.bought > 0) entries.insert(h.first);
    for(Obj *o : st.open_orders("", "entry")) entries.insert((*o)["product"].text());
    gp = plan(settings, day, hist, st.day_pnl(prices), (long long)entries.size());
    gp.today_pnl_int = st.holdings.empty();
    gp.goal_amount_int = settings.is_int("goal_amount");
    gp.capital_int = hist.capital_int && gp.today_pnl_int;
    if(record) {
      const Obj *last = nullptr;
      for(auto it = ledger.records.rbegin(); it != ledger.records.rend(); ++it)
        if(it->get("event")->text() == "goal") { last = &*it; break; }
      bool changed = !last;
      if(last) {
        const Obj *r = last->get("risk_per_trade"), *s = last->get("stop");
        double rv = r ? r->num() : NaN;
        std::string sv = s ? s->pystr() : "None";
        changed = !(rv == gp.risk_per_trade) || sv != gp.stop;
      }
      if(changed) {
        Obj rec = gp.record();
        ledger.append("goal", rec.dict);
      }
    }
    return true;
  }

  // ---- the cycle ----
  std::string cycle_() {
    DayState st = ledger.state();
    if(!st.have_start_cash || st.start_cash.is_none()) {
      yesterday_left_over();
      ledger.append("start_of_day", {{"cash", broker->total_cash_obj()}, {"account", Obj::str(broker->account_id())}});
    }
    {                             // the regime overlay in use (trade_settings_<state>.json): a line when it changes
      std::string last;
      for(auto it = ledger.records.rbegin(); it != ledger.records.rend(); ++it)
        if(it->get("event") && it->get("event")->pystr() == "settings_overlay") { last = it->get("file") ? it->get("file")->pystr() : ""; break; }
      if(last != settings.overlay) ledger.append("settings_overlay", {{"file", Obj::str(settings.overlay)}});
    }
    if(!base_settings.peak_overlays.empty()) {   // the peak layer in use (peak_overlays): a line when it changes
      std::string last = "\x01";
      for(auto it = ledger.records.rbegin(); it != ledger.records.rend(); ++it)
        if(it->get("event") && it->get("event")->pystr() == "peak_layer") { last = it->get("layer") ? it->get("layer")->pystr() : ""; break; }
      if(last != settings.peak_layer || peak_error != last_peak_error) {
        if(peak_error.empty()) ledger.append("peak_layer", {{"layer", Obj::str(settings.peak_layer)}, {"hour_of_week", Obj::integer(clock::hour_of_week(now))}});
        else ledger.append("peak_layer", {{"layer", Obj::str(settings.peak_layer)}, {"hour_of_week", Obj::integer(clock::hour_of_week(now))}, {"error", Obj::str(cut300(peak_error))}});
        last_peak_error = peak_error;
      }
    }
    std::vector<Obj> plan_rows = regression_rows(todays_plan());
    if(agent_own && agent_cfg.own_trades)   // an ai_trader core (oca_cores/agent.h): only its agent's trade plan
      plan_rows = cores::agent::plan_rows(paths.data_dir, clock::day_string(day), agent_cfg, plan_rows);
    std::vector<std::pair<std::string, Obj>> rows;
    for(auto &r : plan_rows) {
      std::string p = r["Product"].text();
      bool f = false;
      for(auto &x : rows) if(x.first == p) { x.second = r; f = true; }
      if(!f) rows.push_back({p, r});
    }
    auto row_of = [&](const std::string &p) -> Obj * { for(auto &x : rows) if(x.first == p) return &x.second; return nullptr; };
    bool weekend = clock::weekday_of_days(day) >= 5;
    st = ledger.state();
    std::vector<std::string> watch;
    std::set<std::string> traded = st.products_traded();
    for(auto &x : rows)
      if(eligible(x.second, settings, weekend).empty() || (settings.ai_no_rules && policy_mode && ai_row(x.second))) {
        if((!traded.count(x.first) || reprice_due(x.first, x.second, st) || (policy_mode && ai_row(x.second))) && peak_ok(&x.second)) watch.push_back(x.first);
      }
    std::vector<std::string> more;
    for(auto &h : st.held()) more.push_back(h.first);
    for(Obj *o : st.open_orders()) more.push_back((*o)["product"].text());
    std::vector<std::string> add;
    for(auto &p : more) if(std::find(watch.begin(), watch.end(), p) == watch.end()) add.push_back(p);
    watch.insert(watch.end(), add.begin(), add.end());
    auto bars = load_bars(watch);
    cycle_bars = bars;           // the entry gates read the cycle's bars (entry_gates.h)
    cycle_regime = RegimeFlag();
    sim_loaded = false;           // similar.h history: loaded at the first entry decision of the cycle
    agent_loaded = false;         // the agent's drops: read at the first entry decision of the cycle
    cycle_bear = settings.regime_gate != "off" && bear_regime(regime_file, cycle_regime);
    broker->update(bars);
    adopt_unknown_places();
    std::map<std::string, double> prices;
    for(auto &pb : bars) {
      Obj rd = reads(pb.second);
      if(Obj *r = row_of(pb.first)) {
        for(auto &kv : rd.dict) r->set(kv.first, kv.second);
        std::string mc = market_character(&pb.second);       // entry_gates.h: bot / panic / fomo / normal
        r->set("Market_Character", mc.empty() ? Obj::none() : Obj::str(mc));
      }
      const Obj *il = rd.get("Intraday_Last");
      if(il && il->truthy()) prices[pb.first] = il->num();
    }
    sync();
    st = ledger.state();
    std::map<std::string, double> positions;
    bool have_pos = !st.held().empty();
    if(have_pos) positions = broker->positions();
    std::string trip_reason = auto_trip_reason(st, settings, prices, have_pos ? &positions : nullptr);
    if(!trip_reason.empty() && !kill.tripped()) trip(trip_reason);
    controls = human::load_controls(paths.mode_dir(mode), day_str());    // human.h
    if(controls.is_none()) {             // a torn file: the day's last good controls stay
      controls = human::load_controls("", "");
      for(auto it = ledger.records.rbegin(); it != ledger.records.rend(); ++it)
        if(it->get("event")->text() == "human_controls") { controls = *it->get("controls"); break; }
    }
    record_controls();
    human_commands(rows, prices);
    manage_exits(rows, prices);
    news_exits_();
    std::vector<std::string> entered;
    std::string note;
    if(policy_mode) {           // a policy core: the newest plan replaces the earlier one, so a working buy of a coin
      DayState sp = ledger.state();   // the newest plan no longer names is cancelled (none of it filled)
      std::set<std::string> named;
      for(auto &r : plan_rows) if(r.get("Product")) named.insert(r.get("Product")->text());
      for(Obj *o : sp.open_orders("", "entry")) {
        std::string p = (*o)["product"].text();
        if(named.count(p) || or0(o->get("filled_qty")) != 0 || sp.holds(p)) continue;
        if(settings.ai_order_keep_min > 0) {   // ai_order_keep_min (12/08): a working buy lives that long before a plan
          std::string cid = (*o)["client_order_id"].text(), placed;   // that leaves it out cancels it (36 of 36 cancelled unfilled 12/01-12/08)
          for(auto &r : ledger.records)
            if(r.get("event")->text() == "placed" && r.get("intent") && r.get("intent")->get("client_order_id") &&
               r.get("intent")->get("client_order_id")->text() == cid) placed = r.get("time")->text();
          if(!placed.empty() && placed > Ledger::iso_et(now - settings.ai_order_keep_min * 60)) continue;
        }
        cancel(*o, "not in the AI's newest plan");
      }
    }
    if(kill.tripped()) note = "kill switch: " + kill.reason();
    else if(plan_rows.empty()) note = "no plan for today";
    else if(in_window(now, settings.entry_start, settings.entry_end)) {
      repriced.clear();
      {
        DayState s2 = ledger.state();
        for(Obj *o : s2.open_orders("", "entry")) {
          std::string p = (*o)["product"].text();
          Obj *r = row_of(p);
          Obj lv;
          if(!r) lv = levels_of(p, rows);
          if(!peak_ok(r ? r : &lv)) { cancel(*o, "peak hours ended"); continue; }
        }
        // an ai_trader plan that moved its buy (owner 11/25: "yes", a newer plan reprices the working order): when the
        // coin's first entry chunk (leg b1) is unfilled and its limit is off the row's buy by more than 0.1%, every
        // open entry chunk of the coin is cancelled (none may have filled), and enter() places the entry again at the
        // new buy this cycle (new client order ids, r<n>). Only b1 is compared: a split entry's lower chunks have
        // their own planned prices (review 11/25: b3 at the add level was cancelled on an unchanged plan)
        DayState s5 = ledger.state();
        std::set<std::string> moved;
        std::map<std::string, double> new_buy;
        for(Obj *o : s5.open_orders("", "entry")) {
          std::string p = (*o)["product"].text(), leg = o->get("leg") ? o->get("leg")->text() : "";
          Obj *r = row_of(p);
          if(leg != "b1" || !r || !r->get("Model") || r->get("Model")->text() != "ai_trader" || or0(o->get("filled_qty")) != 0) continue;
          opt nb = num(*r, "Buy_Start");
          double lim = or0(o->get("limit_price"));
          // a policy core keeps its working buy when the newer plan's price is within 0.5% (no cancel-and-replace churn)
          double tol = policy_mode ? 0.005 : 0.001;
          if(nb && *nb > 0 && lim > 0 && std::fabs(lim - *nb) / *nb > tol) { moved.insert(p); new_buy[p] = *nb; }
        }
        for(auto &p : moved) {
          bool filled = false;
          for(Obj *o : s5.open_orders(p, "entry")) if(or0(o->get("filled_qty")) != 0) filled = true;
          if(filled || s5.holds(p)) continue;
          for(Obj *o : s5.open_orders(p, "entry")) cancel(*o, "the AI plan moved the buy to " + py::repr(new_buy[p]));
          repriced.insert(p);
        }
      }
      DayState s3 = ledger.state();
      GoalPlan gp;
      bool have_gp = goal_plan(s3, prices, gp);
      std::string crash = btc_crash_();
      if(!controls["pause"].is_none()) note = "human: entries paused (" + controls["pause"].pystr() + ")";
      else if(!crash.empty()) {       // btc_crash_cancel act: no buy works into a BTC crash
        DayState s4 = ledger.state();
        for(Obj *o : s4.open_orders("", "entry")) cancel(*o, crash);
        note = crash;
      } else if(have_gp && !gp.stop.empty()) {
        if(gp.cancels_working()) {
          DayState s4 = ledger.state();
          for(Obj *o : s4.open_orders("", "entry")) cancel(*o, "AGBRF: " + gp.stop);
        }
        note = "AGBRF: " + gp.stop;
      } else {
        entered = enter(plan_rows, rows, prices, weekend);
        std::string j;
        for(size_t k = 0; k < entered.size(); k++) j += (k ? ", " : "") + entered[k];
        note = entered.empty() ? "no new entries" : "entered " + j;
      }
    } else {
      DayState s2 = ledger.state();
      for(Obj *o : s2.open_orders("", "entry")) cancel(*o, "entry window closed");
      note = "outside the entry window";
    }
    ledger.append("cycle_ok");
    st = ledger.state();
    return note + "; holding " + std::to_string(st.held().size()) + ", open orders " + std::to_string(st.open_orders().size()) +
           ", day P&L " + py::f(st.day_pnl(prices), 2) + " (fees " + py::f(st.fees(), 2) + ")";
  }

  void yesterday_left_over() {
    int64_t prev = day - 1;
    std::string path = paths.ledger_file(mode, clock::day_string(prev));
    if(!std::filesystem::exists(path)) return;
    Ledger old(path, clock);
    DayState st = old.state();
    std::set<std::string> left;
    for(auto &h : st.held()) left.insert(h.first);
    for(Obj *o : st.open_orders()) left.insert((*o)["product"].text());
    if(left.empty()) return;
    std::string ls;
    for(auto &p : left) ls += (ls.empty() ? "" : ", ") + p;
    log("left over from " + clock::day_string(prev) + ": " + ls + "; flattening it");
    Ledger today = ledger;
    int64_t keep_day = day;
    ledger = old; day = prev;
    std::string result = flatten("left over from " + clock::day_string(prev));
    Ledger done = ledger;
    ledger = today; day = keep_day;
    DayState s2 = done.state();
    std::set<std::string> still;
    for(auto &h : s2.held()) still.insert(h.first);
    for(Obj *o : s2.open_orders()) still.insert((*o)["product"].text());
    Obj lo = Obj::new_list(), so = Obj::new_list();
    for(auto &p : left) lo.push(Obj::str(p));
    for(auto &p : still) so.push(Obj::str(p));
    ledger.append("left_over", {{"day", Obj::str(clock::day_string(prev))}, {"products", lo}, {"result", Obj::str(result)}, {"still", so}});
    if(!still.empty()) {
      std::string ss;
      for(auto &p : still) ss += (ss.empty() ? "" : ", ") + p;
      trip(clock::day_string(prev) + " positions or orders still open after the flatten: " + ss);
    }
  }

  // an AI policy core (oca_cores/agent.h policy_on, personal 11/27: "the trader enforces the agent's own caps from that
  // file as its only limits"): virtual only; the caps of agent/policy.json replace the settings' limits, a missing
  // cap is no limit but the account's cash. The daily loss and trade caps refuse new entries (enter) instead of
  // tripping the kill switch, so the learner starts again the next day
  void apply_agent_policy() {
    policy_mode = agent_own && agent_cfg.own_trades && mode == "virtual" && cores::agent::policy_on(paths.data_dir);
    if(!policy_mode) return;
    policy_caps = cores::agent::load_policy(paths.data_dir)["caps"];
    const double NOLIM = 1e15;
    settings.max_position_dollars = policy_cap("max_position_dollars", NOLIM);
    settings.max_risk_per_trade = policy_cap("max_risk_per_trade", NOLIM);
    settings.max_total_exposure = policy_cap("max_total_exposure", NOLIM);
    settings.max_open_positions = (long long)policy_cap("max_open_positions", 1e9);
    settings.max_losses_per_day = (long long)policy_cap("max_losses_per_day", 0);
    settings.max_daily_loss = NOLIM;
    settings.max_orders_per_day = 1000000000LL;
    settings.goal_enabled = false;
  }
  double policy_cap(const char *k, double dflt) const {
    return policy_caps.is_object() && policy_caps.contains(k) && policy_caps[k].is_number() ? policy_caps[k].get<double>() : dflt;
  }
  static bool ai_row(const Obj &row) { return row.get("Model") && row.get("Model")->text() == "ai_trader"; }
  // a policy core's AI row may enter a coin again after its last trade closed, once per newer plan (not while it is
  // held or working): the plan time of the coin's last entry differs from the row's
  bool ai_reentry_ok(const std::string &product, const Obj &row, DayState &st) {
    if(!policy_mode || !ai_row(row) || st.holds(product) || !st.open_orders(product).empty()) return false;
    std::string plan = row.get("AI_Plan") ? row.get("AI_Plan")->pystr() : "", last;
    if(plan.empty()) return false;
    for(auto &r : ledger.records)
      if(r.get("event")->text() == "entry_mode" && r.get("product") && r.get("product")->text() == product) last = r.get("ai_plan") ? r.get("ai_plan")->pystr() : "";
    return last != plan;
  }
  // the agent's trades today (its trades-a-day cap): entries that filled, each first chunk (leg b1, any reprice or
  // re-entry suffix) once; an unfilled, cancelled or repriced buy is no trade
  long long trades_today() {
    std::set<std::string> ids;
    for(auto &r : ledger.records) {
      if(r.get("event")->text() != "status" || !r.get("client_order_id")) continue;
      std::string cid = r.get("client_order_id")->text();
      size_t b = cid.rfind("b1");
      if(b == std::string::npos || or0(r.get("filled_qty")) <= 0) continue;
      ids.insert(cid);
    }
    return (long long)ids.size();
  }
  long long entries_today(const std::string &product = "") {
    long long n = 0;
    for(auto &r : ledger.records)
      if(r.get("event")->text() == "entry_mode" && (product.empty() || (r.get("product") && r.get("product")->text() == product))) n++;
    return n;
  }

  // peak_overlays: the layer of this hour (peak_layer.h) over the settings the trader started with, every pass
  void apply_peak_layer() {
    if(!have_base_settings) { base_settings = settings; have_base_settings = true; }
    if(base_settings.peak_overlays.empty()) return;
    std::string layer = peak_layer_for(peak_activity(paths.data_dir + "/screeners/cip/reports/cip_peak_hours.csv"),
                                       clock::hour_of_week(now), base_settings.peak_overlays.contains("weekend"));
    peak_error.clear();
    try { settings = base_settings.with_peak_layer(layer); }
    catch(const std::exception &e) { settings = base_settings; peak_error = e.what(); }
  }

  // an AI plan row's entry waits to be placed again: every entry order of the coin today was cancelled because the plan
  // moved its buy (placed == such cancels), none is open and none is held
  bool reprice_due(const std::string &product, const Obj &row, DayState &st) {
    if(!row.get("Model") || row.get("Model")->text() != "ai_trader") return false;
    if(!st.open_orders(product, "entry").empty() || st.holds(product)) return false;
    long placed = 0, moved = 0;
    for(auto &r : ledger.records) {
      const Obj *e = r.get("event");
      if(!e) continue;
      if(e->text() == "placed" && r.get("intent") && r.get("intent")->get("product") && r.get("intent")->get("product")->text() == product &&
         r.get("intent")->get("purpose") && r.get("intent")->get("purpose")->text() == "entry" && r.get("intent")->get("leg") &&
         r.get("intent")->get("leg")->text() == "b1") placed++;
      if(e->text() == "cancel_requested" && r.get("product") && r.get("product")->text() == product && r.get("reason") &&
         r.get("reason")->text().rfind("the AI plan moved the buy", 0) == 0 && r.get("client_order_id") &&
         r.get("client_order_id")->text().find("b1") != std::string::npos) moved++;
    }
    return placed > 0 && placed == moved;
  }

  bool peak_ok(const Obj *row) {
    if(!settings.require_peak_window) return true;
    if(!row || row->dict.empty()) return false;
    if(row->get("Model") && row->get("Model")->text() == "ai_trader") return true;   // an AI plan row: the agent picked its time
    return in_peak_window(now, row->get("Peak_Start_How"), row->get("Peak_End_How"), settings.peak_window_pad_hours) == 1;
  }

  std::vector<Obj> todays_plan() {
    std::vector<Obj> rows = read_plan(plan_file);
    if(rows.empty()) return {};
    const Obj *td = rows[0].get("Trading_Day");
    std::string d = td ? td->pystr().substr(0, 10) : "";
    if(d != day_str()) { log("Plan " + plan_file + " is for " + d + ", not today " + day_str() + ": no new entries"); return {}; }
    return rows;
  }

  // ---- the CIP regression corrections, only when the owner turned them on (regression_apply.h) ----
  std::vector<Obj> regression_rows(const std::vector<Obj> &plan) {
    std::string source;
    Obj fit = regapply::cip_corrections(paths.data_dir, now, source);
    const Obj *last = nullptr;
    for(auto it = ledger.records.rbegin(); it != ledger.records.rend(); ++it)
      if(it->get("event")->text() == "regression") { last = it->get("source"); break; }
    std::string cur = source.empty() ? "not applied (turned off)" : source;
    if((last || !source.empty()) && (!last || cur != last->pystr())) ledger.append("regression", {{"source", Obj::str(cur)}});
    if(fit.is_none()) return plan;
    std::vector<Obj> out;
    for(auto &r : plan) out.push_back(regapply::apply_row(fit, r));
    return out;
  }

  // ---- human controls (human.h) ----
  void record_controls() {
    const Obj *last = nullptr;
    for(auto it = ledger.records.rbegin(); it != ledger.records.rend(); ++it)
      if(it->get("event")->text() == "human_controls") { last = it->get("controls"); break; }
    bool some = !controls["pause"].is_none() || controls["coins"].truthy();
    if((!last && some) || (last && last->dumps() != controls.dumps())) ledger.append("human_controls", {{"controls", controls}});
  }

  void human_commands(const std::vector<std::pair<std::string, Obj>> &rows, const std::map<std::string, double> &prices) {
    std::set<std::string> done;
    for(auto &r : ledger.records)
      if(r.get("event")->text() == "human") { const Obj *res = r.get("result"); if(!(res && res->kind == Obj::STR && res->s == "waiting")) done.insert(r.get("id")->pystr()); }
    for(auto &c : human::commands(paths.mode_dir(mode))) {
      if(done.count(c.id)) continue;
      std::string why = human::command_problem(c, now);
      Obj d = c.ok ? c.doc : Obj::new_dict();
      const Obj *a = d.get("action"), *co = d.get("coin"), *re = d.get("reason");
      std::string result;
      try { result = why.empty() ? do_human(d, rows, prices) : why; }
      catch(const BrokerError &e) {      // recorded, then the cycle's own error path
        ledger.append("human", {{"id", Obj::str(c.id)}, {"action", a ? *a : Obj::none()}, {"coin", co ? *co : Obj::none()},
                                {"reason", re ? *re : Obj::str("")}, {"result", Obj::str("broker error " + (e.code.empty() ? std::string(e.what()) : e.code))}});
        throw;
      }
      ledger.append("human", {{"id", Obj::str(c.id)}, {"action", a ? *a : Obj::none()}, {"coin", co ? *co : Obj::none()},
                              {"reason", re ? *re : Obj::str("")}, {"result", Obj::str(result)}});
    }
  }

  // cancel the coin's working orders (with `reason`), then a market sell of what the trader holds (a flatten order):
  // "sold N", "waiting" (a cancel still pending: the next cycle sells), "selling" or "nothing held"
  std::string sell_at_market(const std::string &coin, const std::string &reason) {
    DayState st = ledger.state();
    std::vector<Obj> os;
    for(Obj *o : st.open_orders(coin)) if((*o)["purpose"].text() != "flatten") os.push_back(*o);
    for(auto &o : os) cancel(o, reason);
    sync();
    st = ledger.state();
    for(Obj *o : st.open_orders(coin)) if((*o)["purpose"].text() != "flatten") return "waiting";
    const Holding *h = nullptr;
    for(auto &x : st.held()) if(x.first == coin) h = x.second;
    if(!h) return "nothing held";
    if(!st.open_orders(coin, "flatten").empty()) return "selling";
    long long version = 1;
    for(auto &op : st.orders) if(op.second.get("product")->text() == coin && op.second.get("purpose")->text() == "flatten") version++;
    double q = h->qty();
    place(flatten_intent(coin, q, day, version));
    char b[64];
    snprintf(b, sizeof(b), "sold %.8g", q);
    return b;
  }

  // news_exit (the 12/23 simulator night): a held coin named by a bearish weight 3 hack / delisting / insolvency
  // headline of breaking.json is sold at the market (act) or noted (record): one news_exit line per coin and headline;
  // act tries again each cycle until the coin is sold
  void news_exits_() {
    if(settings.news_exit == "off") return;
    std::set<std::string> held;
    for(auto &h : ledger.state().held()) held.insert(h.first);
    for(auto &pi : news_exits(news_file, held)) {
      const std::string &p = pi.first;
      const Obj &it = pi.second;
      std::string iid = it.get("id") && !it.get("id")->is_none() ? it.get("id")->pystr() : "";
      const Obj *last = nullptr;
      for(auto &r : ledger.records)
        if(r.get("event") && r.get("event")->pystr() == "news_exit" && r.get("product") && r.get("product")->pystr() == p &&
           r.get("item") && r.get("item")->pystr() == iid) last = &r;
      if(last) {
        std::string res = last->get("result") ? last->get("result")->pystr() : "";
        if(settings.news_exit == "record" || res.rfind("sold", 0) == 0 || res.rfind("selling", 0) == 0 || !ledger.state().holds(p)) continue;
      }
      std::string title = it.get("title") && !it.get("title")->is_none() ? it.get("title")->pystr() : "";
      std::string source = it.get("source") && !it.get("source")->is_none() ? it.get("source")->pystr() : "";
      std::string result = settings.news_exit == "record" ? "recorded" : sell_at_market(p, "breaking news: " + title);
      ledger.append("news_exit", {{"product", Obj::str(p)}, {"item", Obj::str(iid)}, {"mode", Obj::str(settings.news_exit)},
                                  {"title", Obj::str(title)}, {"source", Obj::str(source)}, {"result", Obj::str(result)}});
      log("news exit " + p + " (" + result + "): " + title);
    }
  }

  // btc_crash_cancel (the 12/23 simulator night): the reason when BTC is btc_crash_pct or more under its high of the
  // last btc_crash_min minutes, else "". record: a btc_crash line at most once per btc_crash_min, the buys go on;
  // act: the reason (the cycle cancels the working buys and places none)
  std::string btc_crash_() {
    if(settings.btc_crash_cancel == "off") return "";
    std::string mdir = regime_file.empty() ? "" : fs::path(regime_file).parent_path().string();
    double ch = early::btc_crash(mdir, now, settings.btc_crash_min);
    if(!(ch == ch && ch <= -settings.btc_crash_pct / 100)) return "";
    std::string why = "BTC " + early::pct(ch) + " from its " + std::to_string(settings.btc_crash_min) + " minute high: alts fall with it";
    if(settings.btc_crash_cancel == "act") return why;
    std::string since = Ledger::iso_et(now - settings.btc_crash_min * 60);
    for(auto &r : ledger.records)
      if(r.get("event") && r.get("event")->pystr() == "btc_crash" && r.get("time") && r.get("time")->pystr() > since) return "";
    ledger.append("btc_crash", {{"mode", Obj::str("record")}, {"reason", Obj::str(why)}, {"btc_change", Obj::number(ch)}});
    return "";
  }

  std::string do_human(const Obj &d, const std::vector<std::pair<std::string, Obj>> &rows, const std::map<std::string, double> &prices) {
    std::string action = d.get("action")->text(), coin = d.get("coin") ? d.get("coin")->pystr() : "";
    DayState st = ledger.state();
    if(action == "cancel_buys") {
      std::vector<Obj> buys;
      for(Obj *o : st.open_orders("", "entry")) if(coin == "*" || (*o)["product"].text() == coin) buys.push_back(*o);
      for(auto &o : buys) cancel(o, "human: cancel buys");
      return "cancelled " + std::to_string(buys.size());
    }
    if(action == "cancel_order") {
      Obj *o = st.order(d.get("order") ? d.get("order")->pystr() : "");
      if(!o || !open_status((*o)["status"].text()) || (*o)["purpose"].text() != "entry") return "no such working buy";
      Obj copy = *o;
      cancel(copy, "human: cancel order");
      return "cancelled";
    }
    if(action == "sell_now") return sell_at_market(coin, "human: sell now");
    // raise_stop
    Obj pf = human::f_of(d.get("price"));
    const Holding *h = nullptr;
    for(auto &x : st.held()) if(x.first == coin) h = x.second;
    if(!h) return "nothing held";
    if(pf.is_none()) return "no price";
    double price = pf.f;
    auto cs = st.stops.find(coin);
    if(cs != st.stops.end() && price <= cs->second) return "not over the stop " + py::repr(cs->second);
    auto lp = prices.find(coin);
    if(lp != prices.end() && price >= lp->second) return "not under the last price " + py::repr(lp->second);
    ledger.append("stop_moved", {{"product", Obj::str(coin)}, {"stop_price", Obj::number(price)}, {"reason", Obj::str("human")}});
    std::vector<Obj> xs;
    for(Obj *o : st.open_orders(coin, "exit")) xs.push_back(*o);
    for(auto &o : xs) cancel(o, "human: stop raised");
    sync();
    if(ledger.state().open_orders(coin, "exit").empty()) place_exits(coin, levels_of(coin, rows));
    return "stop " + py::repr(price);
  }

  std::vector<std::pair<std::string, Bars>> cycle_bars;      // this cycle's 5 minute bars (the entry gates)
  std::string regime_file;      // $OCAvar/oca_market/regime.json ("" = no regime gate: replays, tests)
  std::string news_file;        // $OCAvar/oca_news/breaking.json ("" = no news gate: replays, tests)
  bool agent_reads = false;     // the AI agent core's pick_review decisions (oca_cores/agent.h): real runs only
  bool agent_loaded = false;
  TradeSettings base_settings;  // the settings before the peak layer (apply_peak_layer)
  bool have_base_settings = false;
  std::string peak_error, last_peak_error;
  std::set<std::string> repriced;   // this cycle's AI entries cancelled to be placed again at the plan's new buy
  bool agent_own = false;       // an ai_trader core (agent.own_trades): agent_cfg is its core.json agent block
  cores::agent::Config agent_cfg;
  bool policy_mode = false;     // an AI policy core this cycle (apply_agent_policy)
  nlohmann::ordered_json policy_caps;
  std::map<std::string, std::string> agent_drops;
  RegimeFlag cycle_regime;      // this cycle's regime flag (entry_gates.h bear_regime)
  bool cycle_bear = false;
  bool sim_loaded = false;
  std::vector<similar::Past> sim_hist;
  std::string sim_state;
  long long sim_fear_greed = -1;

  // similar.h: how similar past setups ended; one similar_setups ledger line per coin and day; the refusal reason
  // early_check (early_signals.h): the chase, order flow, BTC and unlock gates for a long entry; "" = go. In record
  // mode each tripped gate writes a gate_flag line and the entry goes ahead.
  std::string early_check(const std::string &product, const Obj &row, const std::string &md) {
    std::string mdir = regime_file.empty() ? "" : fs::path(regime_file).parent_path().string();
    std::string out;
    using Kv = std::vector<std::pair<std::string, Obj>>;
    auto gate = [&](const std::string &mode, const char *name, const std::string &why, const Kv &extra) {
      if(why.empty() || !out.empty()) return;
      if(mode == "block") { out = why; return; }
      Kv rec = {{"product", Obj::str(product)}, {"gate", Obj::str(name)}, {"mode", Obj::str(md)}, {"reason", Obj::str(why)}};
      rec.insert(rec.end(), extra.begin(), extra.end());
      ledger.append("gate_flag", rec);
    };
    bool need_flow = settings.flow_gate != "off" || settings.chase_gate != "off";
    early::Flow fl;
    if(need_flow && !mdir.empty()) fl = early::flow(mdir, product, now, settings.flow_window_min);
    auto flow_obj = [&]() {
      return Kv{{"prints", Obj::integer(fl.prints)}, {"books", Obj::integer(fl.books)},
                {"buy_share", fl.buy_share == fl.buy_share ? Obj::number(fl.buy_share) : Obj::none()},
                {"book_ratio", fl.book_ratio == fl.book_ratio ? Obj::number(fl.book_ratio) : Obj::none()}};
    };
    if(settings.chase_gate != "off") {
      std::string why;
      opt ch = num(row, "Change_24h");
      if(ch && *ch >= settings.chase_max_change_24h)
        why = "chasing: up " + early::pct(*ch) + " in 24h (chase_max_change_24h " + early::pct(settings.chase_max_change_24h) + ")";
      if(why.empty()) {
        const Bars *cb = nullptr;
        for(auto &x : cycle_bars) if(x.first == product) { cb = &x.second; break; }
        double vx = early::last_hour_volume_x(cb);
        bool buyers = fl.buy_share == fl.buy_share && fl.buy_share >= settings.flow_min_buy_share;
        if(vx == vx && vx >= settings.chase_volume_x && !buyers)
          why = "chasing: last hour at " + py::f(vx, 1) + "x volume without buyers in charge";
      }
      Kv x = flow_obj();
      if(ch) x.push_back({"change_24h", Obj::number(*ch)});
      gate(settings.chase_gate, "chase", why, x);
    }
    if(settings.flow_gate != "off") {
      std::string why;
      if(!fl.prints || !fl.books) why = "no order flow read in the last " + std::to_string(settings.flow_window_min) + " minutes";
      else if(fl.buy_share < settings.flow_min_buy_share)
        why = "order flow: buys " + py::f(100 * fl.buy_share, 0) + "% of prints (flow_min_buy_share " + py::f(100 * settings.flow_min_buy_share, 0) + "%)";
      else if(fl.book_ratio < settings.flow_min_book_ratio)
        why = "order flow: book bid/ask depth " + py::f(fl.book_ratio, 2) + " (flow_min_book_ratio " + py::f(settings.flow_min_book_ratio, 2) + ")";
      gate(settings.flow_gate, "flow", why, flow_obj());
    }
    if(settings.btc_gate != "off") {
      std::string why;
      double b4 = early::btc_change_4h(mdir, now);
      if(b4 == b4 && b4 <= -settings.btc_drop_4h_pct / 100) why = "BTC " + early::pct(b4) + " in 4 hours: alts fall with it";
      else if(early::in_et_window(now, settings.no_long_start, settings.no_long_end))
        why = "no new longs " + settings.no_long_start + " to " + settings.no_long_end + " ET";
      gate(settings.btc_gate, "btc", why, Kv{{"btc_4h", b4 == b4 ? Obj::number(b4) : Obj::none()}});
    }
    if(settings.unlock_gate != "off")
    {
      // the core's own etc/oca_unlocks.json, else the main data root's (the regime file's $OCA_DATA/var/oca_market/..)
      std::string uf = paths.data_dir + "/etc/oca_unlocks.json";
      if(!fs::exists(uf) && !mdir.empty()) uf = (fs::path(mdir).parent_path().parent_path() / "etc" / "oca_unlocks.json").string();
      gate(settings.unlock_gate, "unlock", early::unlock_near(uf, product, now, settings.unlock_days_before), Kv{});
    }
    return out;
  }

  // when similar_gate is block and similar_min_n or more of them lost on average
  std::string similar_check(const std::string &product, const Obj &row) {
    if(!sim_loaded) {
      std::string hist_file = regime_file.empty() ? "" : (fs::path(regime_file).parent_path() / "regime_history.jsonl").string();
      sim_hist = similar::history(paths.mode_dir(mode), clock::day_string(day), paths.data_dir + "/screeners/cip/validation/learning.jsonl", hist_file);
      sim_state = regime_state(regime_file);
      sim_fear_greed = regime_fear_greed(regime_file);
      sim_loaded = true;
    }
    similar::Summary out = similar::summarize(similar::features(row, sim_state, clock::to_et(now).hour), sim_hist);
    bool have = false;
    for(auto &r : ledger.records)
      if(r.get("event") && r.get("event")->pystr() == "similar_setups" && r.get("product") && r.get("product")->pystr() == product) { have = true; break; }
    if(!have) {
      NewsFlag nf;
      int news = breaking_news(news_file, product, nf) ? (nf.market_wide ? 1 : 2) : 0;
      ledger.append("similar_setups", {{"product", Obj::str(product)}, {"n", Obj::integer(out.n)}, {"wins", Obj::integer(out.wins)},
                                       {"avg_net_pct", out.have_avg ? Obj::number(out.avg) : Obj::none()},
                                       {"conditions", similar::conditions(sim_state, sim_fear_greed, similar::text_of(row.get("Market_Character")), news, out)}});
    }
    if(settings.similar_gate == "block" && out.n >= settings.similar_min_n && out.have_avg && out.avg < 0)
      return "similar setups lost: " + std::to_string(out.n) + " of them, " + std::to_string(out.wins) + " won, average " + py::f(100 * out.avg, 2) + "%";
    return "";
  }
  std::vector<std::pair<std::string, Bars>> load_bars(const std::vector<std::string> &products) {
    std::vector<std::pair<std::string, Bars>> out;
    if(!bars_loader) return out;
    for(auto &p : products) {
      Bars b;
      try { b = bars_loader(p); }
      catch(const std::exception &e) { log(p + ": no fresh bars (" + e.what() + ")"); continue; }
      if(!b.size()) continue;
      bool f = false;
      for(auto &x : out) if(x.first == p) { x.second = b; f = true; }
      if(!f) out.push_back({p, b});
    }
    return out;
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

  static bool target_filled(DayState &st, const std::string &product, const std::string &leg) {
    for(auto &p : st.orders) {
      const Obj &o = p.second;
      if(o.get("product")->text() == product && o.get("leg")->text() == leg && o.get("status")->text() == "FILLED" &&
         or0(o.get("filled_price")) >= or0(o.get("limit_price")) * (1 - 1e-9))
        return true;
    }
    return false;
  }

  std::string first_exit_mode(const std::string &product) const {
    for(auto &r : ledger.records)
      if(r.get("event")->text() == "exit_mode" && r.get("product") && r.get("product")->text() == product) return r.get("mode")->text();
    return "";
  }

  void manage_exits(const std::vector<std::pair<std::string, Obj>> &rows, const std::map<std::string, double> &prices) {
    const TradeSettings &s = settings;
    DayState st = ledger.state();
    for(auto &hp : st.held()) {
      const std::string &product = hp.first;
      const Holding &h = *hp.second;
      Obj levels = levels_of(product, rows);
      Obj live = levels;
      for(auto &x : rows) if(x.first == product) for(auto &kv : x.second.dict) if(READ_KEYS().count(kv.first)) live.set(kv.first, kv.second);
      std::string md = st.exit_modes.count(product) ? st.exit_modes[product] : "";
      if(md.empty()) {
        md = exit_mode(live, s.split_min_reward_risk, s.ladder_min_reward_risk);
        ledger.append("exit_mode", {{"product", Obj::str(product)}, {"mode", Obj::str(md)}, {"reads", reads_of(live)}});
      }
      std::vector<Obj *> open_exits = st.open_orders(product, "exit");
      py::Sum cov;
      for(Obj *o : open_exits) cov.add((*o)["base_size"].num() - or0(o->get("filled_qty")));
      double covered = cov.value();
      if(open_exits.empty()) { place_exits(product, levels); continue; }
      std::string reprice;
      if(std::fabs(covered - h.qty()) > 1e-6 * h.qty()) reprice = "resize exits to " + py::g(h.qty(), 8);
      opt t1 = num(levels, "Sell_Target_1");
      if(!policy_mode && md != TARGET1 && weakened(live) && t1 && *t1) {     // a policy core: the agent's own exits
        ledger.append("exit_mode", {{"product", Obj::str(product)}, {"mode", Obj::str(TARGET1)}, {"reads", reads_of(live)},
                                    {"note", Obj::str("5 minute trend turned bearish: everything to Target 1")}, {"downgraded", Obj::boolean(true)}});
        if(reprice.empty()) reprice = "trend weakened: everything to Target 1";
      }
      std::string fm = first_exit_mode(product);
      std::string hit_leg = fm == SPLIT ? "x1" : fm == LADDER ? "x2" : "";
      if(!policy_mode && !hit_leg.empty() && target_filled(st, product, hit_leg)) {
        double even = broker->round_price(product, h.avg_cost() * (1 + round_trip_fee / 100), "stop");
        auto it = prices.find(product);
        bool any_low = false;
        for(Obj *o : open_exits) if(or0(o->get("stop_price")) < even * (1 - 1e-9)) any_low = true;
        if((it == prices.end() || it->second > even) && any_low) {
          ledger.append("stop_moved", {{"product", Obj::str(product)}, {"stop_price", Obj::number(even)},
                                       {"reason", Obj::str("break-even after the first target")}});
          if(reprice.empty()) reprice = "stop to break-even";
        }
      }
      if(!reprice.empty()) {
        for(Obj *o : open_exits) cancel(*o, reprice);
        sync();
        DayState s2 = ledger.state();
        if(s2.open_orders(product, "exit").empty()) place_exits(product, levels);
      }
    }
  }

  void place_exits(const std::string &product, const Obj &levels) {
    DayState st = ledger.state();
    const Holding *h = nullptr;
    for(auto &x : st.held()) if(x.first == product) h = x.second;
    if(!h) return;
    long long version = (st.exit_versions.count(product) ? st.exit_versions[product] : 0) + 1;
    opt stop;
    if(st.stops.count(product) && st.stops[product]) stop = st.stops[product];
    else stop = num(levels, "Stop_Exit");
    std::string md = st.exit_modes.count(product) && !st.exit_modes[product].empty() ? st.exit_modes[product] : TARGET1;
    opt t1o = num(levels, "Sell_Target_1");
    double t1 = t1o && *t1o ? *t1o : 0;
    std::vector<int> hit;
    for(auto &p : st.orders) {
      const Obj &o = p.second;
      if(o.get("product")->text() == product && o.get("purpose")->text() == "exit" && target_filled(st, product, o.get("leg")->text()))
        hit.push_back(std::stoi(o.get("leg")->text().substr(1)));
    }
    int mh = hit.empty() ? 0 : *std::max_element(hit.begin(), hit.end());
    int first = md == TARGET1 ? 1 : 1 + mh;
    // max_target1_pct (11/30): the targets no further than that over the average cost (a day's reach in this market; PROD's
    // Target 1 sat 5-12% up and 11 of 13 trades ended at the flatten), never under the fee round trip + min_target_net_pct;
    // a policy core keeps the agent's own exits
    opt day_cap;
    if(settings.max_target1_pct > 0 && !policy_mode && h->avg_cost() > 0) {
      double c = h->avg_cost() * (1 + settings.max_target1_pct / 100);
      double fee_floor = h->avg_cost() * (1 + (round_trip_fee + settings.min_target_net_pct) / 100);
      day_cap = broker->round_price(product, c > fee_floor ? c : fee_floor, "sell");
    }
    auto intents = exit_intents(product, h->qty(), levels, md, day, version, stop, settings.min_order_dollars, day_cap,
                                broker->size_step_of(product, t1), first);
    if(intents.empty())
      intents = exit_intents(product, h->qty(), levels, TARGET1, day, version, stop, settings.min_order_dollars,
                             num(levels, "Sell_Target_" + std::to_string(hit.empty() ? 1 : mh)), broker->size_step_of(product, t1), 1);
    for(auto &i : intents) place(i, version);
  }

  // min_net_reward_risk (12/08): Target 1's net gain after the fee round trip, under the max_target1_pct cap the exits
  // use, must be at least min_net_reward_risk times the stop's net loss; else why the entry is refused (since 11/30 PROD
  // won 64% with the 3% cap but its average loss was 3 times its average win)
  std::string reward_risk_check(const std::vector<OrderIntent> &intents, const Obj &row) const {
    py::Sum sum, q;
    for(auto &i : intents) { sum.add(i.base_size * (i.limit_price ? *i.limit_price : 0)); q.add(i.base_size); }
    if(q.value() <= 0) return "";
    double avg = sum.value() / q.value();
    opt stop = num(row, "Stop_Exit"), t1 = num(row, "Sell_Target_1");
    if(!stop || !t1 || avg <= 0) return "no Target 1 or stop to weigh";
    double tgt = *t1;
    if(settings.max_target1_pct > 0) tgt = std::min(tgt, avg * (1 + settings.max_target1_pct / 100));
    double reward = 100 * (tgt / avg - 1) - round_trip_fee, risk = 100 * (1 - *stop / avg) + round_trip_fee;
    if(risk <= 0 || reward >= settings.min_net_reward_risk * risk) return "";
    return "Target 1 nets " + py::f(reward, 2) + "%, under " + py::g(settings.min_net_reward_risk, 6) + " x the stop's " + py::f(risk, 2) + "% net loss";
  }

  static std::string cut300(const std::string &s) {     // s[:300] by characters (UTF-8)
    size_t i = 0, k = 0;
    while(i < s.size() && k < 300) { unsigned char c = (unsigned char)s[i]; i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; k++; }
    return s.substr(0, std::min(i, s.size()));
  }

  std::vector<std::string> enter(const std::vector<Obj> &plan_rows, std::vector<std::pair<std::string, Obj>> &rows,
                                 const std::map<std::string, double> &prices, bool weekend) {
    std::vector<std::string> entered;
    std::map<std::string, std::string> refused;
    for(auto &r : ledger.records)
      if(r.get("event")->text() == "refused") refused[r.get("product")->text()] = r.get("reason")->pystr();
    std::set<std::string> manual_coins = manual.products_in_use();    // a manual ticket's coin: the trader keeps out
    std::set<std::string> pending_unknown = unknown_place_products();   // a place_unknown coin waits for its answer
    std::set<std::string> rejected;          // a broker reject of an entry refuses the coin for the rest of the day
    for(auto &r : ledger.records)
      if(r.get("event")->text() == "rejected") rejected.insert(r.get("product") ? r.get("product")->pystr() : "None");
    for(auto &pr : plan_rows) {
      std::string product = pr.get("Product")->text();
      Obj row = pr;
      for(auto &x : rows) if(x.first == product) row = x.second;     // the row refreshed with this cycle's reads
      DayState st = ledger.state();
      bool again = reprice_due(product, pr, st);
      if(again) repriced.insert(product);
      bool reentry = st.products_traded().count(product) && !again && ai_reentry_ok(product, row, st);
      if((st.products_traded().count(product) && !again && !reentry) || rejected.count(product) || pending_unknown.count(product)) continue;
      // ai_no_rules (owner 12/08: "The AI cores should have not rules, restrictions, or limits"): the AI's own plan rows skip
      // the preset filters and gates; only its own policy caps, the cash, a real price and the human controls apply
      bool free_ai = settings.ai_no_rules && policy_mode && ai_row(row);
      std::string reason = free_ai ? (buy_levels(row, FULL).empty() ? std::string("no buy / stop levels") : std::string("")) : eligible(row, settings, weekend);
      if(reason.empty() && policy_mode && ai_row(row)) {     // the agent's own daily caps
        double cap = policy_cap("max_daily_loss", 0);
        if(cap > 0 && st.day_pnl(prices) <= -cap) reason = "the agent's daily loss cap " + py::f(cap, 2) + " reached";
        long long tc = (long long)policy_cap("max_trades_per_day", 0);
        if(reason.empty() && tc > 0 && trades_today() >= tc) reason = "the agent's cap of " + std::to_string(tc) + " trades a day reached";
      }
      if(reason.empty() && manual_coins.count(product)) reason = "manual trade in this coin";
      const Obj *hc = controls["coins"].get(product);
      if(reason.empty() && hc && !hc->get("block")->is_none()) reason = "human: blocked (" + hc->get("block")->pystr() + ")";
      if(reason.empty() && settings.require_peak_window && !(row.get("Model") && row.get("Model")->text() == "ai_trader")) {   // an AI plan row: its own time
        int inside = in_peak_window(now, row.get("Peak_Start_How"), row.get("Peak_End_How"), settings.peak_window_pad_hours);
        reason = inside < 0 ? "no peak window in the plan" : inside ? "" : "outside its peak hours";
      }
      if(reason.empty() && !prices.count(product)) reason = "no live price";
      std::string md = reason.empty() ? entry_mode(row) : "";
      if(!md.empty() && policy_mode && ai_row(row)) md = FULL;    // a policy core: one buy at the AI's own price
      if(md == SCALE_IN && settings.single_entry) md = FULL;       // single_entry (12/08): one buy per trade, no averaging down
      if(md == BOTTOM && !bottom_confirmed(row) && !(policy_mode && ai_row(row))) reason = "strong downtrend: waiting for a bottom at the add price";
      std::vector<OrderIntent> intents;
      TradeSettings s = settings;
      bool risk_from_goal = false;
      if(reason.empty()) {
        GoalPlan gp;
        bool have = goal_plan(st, prices, gp);
        if(have && !gp.stop.empty()) break;
        if(have) { s.max_risk_per_trade = gp.risk_per_trade; risk_from_goal = true; }
        if(policy_mode && ai_row(row)) {      // the agent's own size (its plan's dollars, else its caps), within the cash
          opt dl = num(row, "AI_Dollars");
          if(dl && *dl > 0) { s.max_position_dollars = std::min(*dl, s.max_position_dollars); s.max_risk_per_trade = 1e15; }
          double room = broker->cash() / (1 + settings.taker_fee_pct / 100) - 0.01;
          if(s.max_position_dollars > room) s.max_position_dollars = room > 0 ? room : 0;
        }
        reason = broker->product_problem(product);
        if(reason.empty()) {
          double step = broker->size_step_of(product, num(row, "Buy_Start"));
          intents = entry_intents(row, md, s, day, round_trip_fee, step);
          if(reentry) {                          // a policy core's new entry in a coin it traded today: its own ids
            long long n = entries_today(product);
            for(auto &i : intents) i.client_order_id += "e" + std::to_string(n);
          }
          if(repriced.count(product)) {          // a repriced AI entry: its own client order ids (r1, r2, ...)
            int n = 0;
            for(auto &r : ledger.records) if(r.get("event")->text() == "cancel_requested" && r.get("product") && r.get("product")->text() == product &&
                                              r.get("reason") && r.get("reason")->text().rfind("the AI plan moved the buy", 0) == 0 &&
                                              r.get("client_order_id") && r.get("client_order_id")->text().find("b1") != std::string::npos) n++;
            for(auto &i : intents) i.client_order_id += "r" + std::to_string(n);
          }
          if(hc && hc->get("size_factor")->f < 1.0) {      // human: smaller entries in this coin
            std::vector<OrderIntent> kept;
            for(auto &i : intents) { i.base_size = round_down(i.base_size * hc->get("size_factor")->f, step); if(i.base_size > 0) kept.push_back(i); }
            intents = kept;
          }
          if(settings.min_net_reward_risk > 0 && !free_ai && !intents.empty()) reason = reward_risk_check(intents, row);
          double cash = broker->cash();
          auto rs = check_entry(intents, row, st, s, &cash, prices, settings.taker_fee_pct, repriced.count(product) > 0 || reentry);
          if(free_ai) {     // the AI's own trade: only its caps, the cash and a size that rounds to something
            std::vector<std::string> kept;
            for(auto &x : rs)
              if(x.find("orders today") == std::string::npos && x.find("% above the last price") == std::string::npos &&
                 x.find("at or under the stop") == std::string::npos && x.find("already traded today") == std::string::npos)
                kept.push_back(x);
            rs = kept;
          }
          for(size_t k = 0; k < rs.size(); k++) reason += (reason.empty() && k == 0 ? "" : "; ") + rs[k];
        }
      }
      // similar setups first, so every setup that reaches the gates is looked up and recorded (owner 11/23)
      if(reason.empty() && !free_ai && settings.similar_gate != "off") reason = similar_check(product, row);
      if(reason.empty() && !free_ai && settings.news_gate != "off") {
        NewsFlag nf;
        if(breaking_news(news_file, product, nf)) {
          if(settings.news_gate == "block") reason = nf.reason;
          else                              // record only: the entry goes ahead, the flag is measured
            ledger.append("gate_flag", {{"product", Obj::str(product)}, {"gate", Obj::str("news")}, {"mode", Obj::str(md)},
                                        {"reason", Obj::str(nf.reason)}, {"news_time", Obj::str(nf.time)}, {"market_wide", Obj::boolean(nf.market_wide)}});
        }
      }
      if(reason.empty() && settings.max_losses_per_day > 0) {      // session limit: N losing trades and done for the day
        long long losses = 0;
        for(auto &h : st.holdings) if(h.second.bought > 0 && h.second.qty() == 0 && h.second.realized() < 0) losses++;
        if(losses >= settings.max_losses_per_day)
          reason = std::to_string(losses) + " losing trades today: no new entries (max_losses_per_day " + std::to_string(settings.max_losses_per_day) + ")";
      }
      if(reason.empty() && !free_ai && settings.downtrend_gate != "off") {
        const Bars *cb = nullptr;
        for(auto &x : cycle_bars) if(x.first == product) { cb = &x.second; break; }
        GateFlag flag;
        if(downtrend(cb, flag)) {
          if(settings.downtrend_gate == "block") reason = flag.reason;
          else                              // record only: the entry goes ahead, the flag is measured
            ledger.append("gate_flag", {{"product", Obj::str(product)}, {"gate", Obj::str("downtrend")}, {"mode", Obj::str(md)},
                                        {"reason", Obj::str(flag.reason)}, {"price", Obj::number(flag.price)}, {"vwap", Obj::number(flag.vwap)},
                                        {"ema20", Obj::number(flag.ema20)}, {"sar", Obj::str(flag.sar)}});
        }
      }
      if(reason.empty() && !free_ai && settings.regime_gate != "off" && cycle_bear) {
        if(settings.regime_gate == "block") reason = cycle_regime.reason;
        else                                // record only: the entry goes ahead, the flag is measured
          ledger.append("gate_flag", {{"product", Obj::str(product)}, {"gate", Obj::str("regime")}, {"mode", Obj::str(md)},
                                      {"reason", Obj::str(cycle_regime.reason)}, {"state", Obj::str(cycle_regime.state)},
                                      {"drawdown_pct", Obj::number(cycle_regime.drawdown_pct)}});
      }
      if(reason.empty() && !free_ai) reason = early_check(product, row, md);   // early_signals.h (12/08 study)
      if(reason.empty() && !free_ai && agent_reads) {         // the AI agent core: a coin its pick_review dropped today
        if(!agent_loaded) { agent_drops = cores::agent::decision_drops(paths.data_dir, clock::day_string(day), now); agent_loaded = true; }
        auto it = agent_drops.find(product);
        if(it != agent_drops.end()) reason = "dropped by the AI review: " + it->second;
      }
      if(!reason.empty()) {
        if(!refused.count(product) || refused[product] != reason) {
          ledger.append("refused", {{"product", Obj::str(product)}, {"reason", Obj::str(reason)}});
          refused[product] = reason;
        }
        continue;
      }
      if(kill.tripped()) break;
      Obj levels = Obj::new_dict();
      for(auto &k : LEVEL_KEYS()) levels.set(k, row.get(k) ? *row.get(k) : Obj::none());
      for(const char *k : {"Peak_Start_How", "Peak_End_How"}) levels.set(k, row.get(k) ? *row.get(k) : Obj::none());
      if(policy_mode && ai_row(row))        // a policy core: the plan it came from and the agent's size (ai_reentry_ok)
        ledger.append("entry_mode", {{"product", Obj::str(product)}, {"mode", Obj::str(md)}, {"reads", reads_of(row)}, {"levels", levels},
                                     {"risk_per_trade", Obj::number(s.max_risk_per_trade)}, {"position_dollars", Obj::number(s.max_position_dollars)},
                                     {"ai_plan", row.get("AI_Plan") ? *row.get("AI_Plan") : Obj::str("")}});
      else
      ledger.append("entry_mode", {{"product", Obj::str(product)}, {"mode", Obj::str(md)}, {"reads", reads_of(row)}, {"levels", levels},
                                   {"risk_per_trade", risk_from_goal ? Obj::number(s.max_risk_per_trade) : settings.val("max_risk_per_trade", s.max_risk_per_trade)}});
      py::Sum total;
      try {
        for(auto &i : intents) { place(i); total.add(i.base_size); }
      } catch(const BrokerError &e) {
        if(e.error_class != "reject") throw;     // rate / infra / auth: the cycle's error path and the kill switch
        // a broker reject of this order (too large for the coin's volume, price protection, product status ...) is
        // permanent for the coin today: recorded and refused, never retried every cycle (oca_public 8f75928: one
        // ORDER_TOO_LARGE retried 5 cycles tripped the kill switch for the whole day)
        std::string reason = "broker rejected the entry: " + (e.code.empty() ? std::string(e.what()) : e.code);
        std::string msg = e.what();
        ledger.append("rejected", {{"product", Obj::str(product)}, {"code", e.code.empty() ? Obj::none() : Obj::str(e.code)},
                                   {"message", Obj::str(cut300(msg))}});
        ledger.append("refused", {{"product", Obj::str(product)}, {"reason", Obj::str(reason)}});
        refused[product] = reason;
        continue;
      }
      entered.push_back(product + " (" + md + ", " + py::g(total.value(), 8) + ")");
    }
    return entered;
  }

  // ---- place_unknown (review 11/21 S3) ----
  static constexpr int64_t PLACE_UNKNOWN_FINAL_S = 15 * 60;   // not found this long after the failed place: final
  // the place_unknown intents not resolved yet: client order id -> the place_unknown record
  std::vector<std::pair<std::string, const Obj *>> unknown_places() const {
    std::set<std::string> resolved;
    std::vector<std::pair<std::string, const Obj *>> out;
    for(auto &r : ledger.records)
      if(r.get("event")->text() == "place_unknown_resolved" && r.get("client_order_id")) resolved.insert(r.get("client_order_id")->text());
    for(auto &r : ledger.records)
      if(r.get("event")->text() == "place_unknown" && r.get("intent")) {
        std::string cid = r.get("intent")->get("client_order_id")->text();
        if(resolved.count(cid)) continue;
        bool have = false;
        for(auto &x : out) if(x.first == cid) have = true;
        if(!have) out.push_back({cid, &r});
      }
    return out;
  }
  std::set<std::string> unknown_place_products() const {
    std::set<std::string> out;
    for(auto &u : unknown_places()) out.insert(u.second->get("intent")->get("product")->text());
    return out;
  }
  // each unresolved place_unknown asked of the broker: found -> adopted (placed + sync), so a fill gets its exits and
  // the flatten; not found -> final after PLACE_UNKNOWN_FINAL_S; a broker error -> asked again next pass
  std::vector<std::string> adopt_unknown_places() {
    std::vector<std::string> out;
    auto pending = unknown_places();
    if(pending.empty()) return out;
    std::vector<std::pair<std::string, Obj>> todo;
    for(auto &u : pending) todo.push_back({u.first, *u.second});      // copies: append() grows ledger.records
    DayState st = ledger.state();
    bool any = false;
    for(auto &u : todo) {
      const std::string &cid = u.first;
      const Obj &rec = u.second;
      if(st.order(cid)) {
        ledger.append("place_unknown_resolved", {{"client_order_id", Obj::str(cid)}, {"found", Obj::boolean(true)}, {"how", Obj::str("already in the ledger")}});
        continue;
      }
      Obj d;
      bool found = false;
      try { found = broker->find_order(cid, rec.get("intent")->get("product")->text(), d); }
      catch(const BrokerError &e) {
        if(e.auth_failure) throw;
        log("place_unknown " + cid + ": the broker could not be asked (" + std::string(e.what()) + "), again next pass");
        continue;
      }
      if(found) {
        const Obj *oid = d.get("order_id");
        ledger.append("placed", {{"intent", *rec.get("intent")}, {"order_id", oid ? *oid : Obj::none()},
                                 {"version", rec.get("version") ? *rec.get("version") : Obj::integer(1)}, {"adopted", Obj::boolean(true)}});
        ledger.append("place_unknown_resolved", {{"client_order_id", Obj::str(cid)}, {"found", Obj::boolean(true)}, {"how", Obj::str("adopted after a failed place")}});
        log("place_unknown " + cid + ": the order exists, adopted");
        out.push_back(cid);
        any = true;
      } else {
        int64_t at = rec.get("at") ? rec.get("at")->i : 0;
        if(now - at >= PLACE_UNKNOWN_FINAL_S)
          ledger.append("place_unknown_resolved", {{"client_order_id", Obj::str(cid)}, {"found", Obj::boolean(false)}, {"how", Obj::str("the broker has no such order")}});
      }
    }
    if(any) sync();
    return out;
  }

  // ---- broker calls, each recorded in the ledger ----
  void place(const OrderIntent &in, long long version = 1) {
    OrderIntent intent = broker->normalize(in);
    Obj res;
    try { res = broker->place(intent.record()); }
    catch(const BrokerError &e) {
      // a real exchange may have the order after a timeout / network / 5xx (review 11/21 S3, OSA b3ae794): the
      // intent is kept as place_unknown and adopt_unknown_places asks the broker about it each pass
      if(broker->place_may_survive_errors() && e.error_class == "infra") {
        std::string m = e.what();
        ledger.append("place_unknown", {{"intent", intent.record()}, {"version", Obj::integer(version)}, {"at", Obj::integer(now)},
                                        {"error", Obj::str(cut300(m))}});
      }
      throw;
    }
    const Obj *oid = res.get("order_id");
    ledger.append("placed", {{"intent", intent.record()}, {"order_id", oid ? *oid : Obj::none()}, {"version", Obj::integer(version)}});
    sync();
  }

  void cancel(const Obj &order, const std::string &reason) {
    std::string cid = order.get("client_order_id")->text();
    broker->cancel(cid);
    ledger.append("cancel_requested", {{"client_order_id", Obj::str(cid)}, {"product", *order.get("product")}, {"reason", Obj::str(reason)}});
    Obj d;
    if(broker->order(cid, d) && d["status"].text() != order.get("status")->text()) {
      std::vector<std::pair<std::string, Obj>> data = {{"client_order_id", Obj::str(cid)}, {"product", *order.get("product")}};
      for(auto &kv : d.dict) data.push_back(kv);
      ledger.append("status", data);
    }
  }

  Obj levels_of(const std::string &product, const std::vector<std::pair<std::string, Obj>> &rows) const {
    for(auto it = ledger.records.rbegin(); it != ledger.records.rend(); ++it) {
      const Obj &r = *it;
      const Obj *lv = r.get("levels");
      if(r.get("event")->text() == "entry_mode" && r.get("product")->text() == product && lv && lv->truthy()) return *lv;
    }
    Obj out = Obj::new_dict();
    const Obj *row = nullptr;
    for(auto &x : rows) if(x.first == product) row = &x.second;
    for(auto &k : LEVEL_KEYS()) out.set(k, row && row->get(k) ? *row->get(k) : Obj::none());
    for(const char *k : {"Peak_Start_How", "Peak_End_How"}) out.set(k, row && row->get(k) ? *row->get(k) : Obj::none());
    return out;
  }

  std::string broker_error(const BrokerError &e) {
    ledger.append("error", {{"message", Obj::str(e.what())}, {"status", e.status}, {"code", Obj::str(e.code)}});
    log(std::string("Broker error: ") + e.what());
    DayState st = ledger.state();
    if(kill.tripped()) {}
    else if(e.auth_failure) trip(std::string("authentication failed: ") + e.what());
    else if(st.error_streak >= settings.max_api_errors) trip(std::to_string(st.error_streak) + " broker errors in a row");
    return std::string("broker error: ") + e.what();
  }
};

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_TRADER_H__
