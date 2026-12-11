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
// trader_page.h: the trader page (oca_public python/oca_trader/report.py's twin, byte for byte): the account, the
// equity curve, every day and every trade, what is open now, from the ledgers of a mode:
//
//   screeners/cip/trader/cip_trader.inc.html (+ _public), cip_trader.html, cip_trader_trades.csv, cip_trader_days.csv,
//   cip_trader.json (the headline numbers)
//
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PAGES_TRADER_PAGE_H__
#define __OCA_PAGES_TRADER_PAGE_H__

#include <algorithm>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "cip_pages.h"
#include "frame.h"
#include "htmlkit.h"
#include "ledger.h"

namespace oca {
namespace pages {
namespace trader_page {

namespace tfs = std::filesystem;
using oca::trader::DayState;
using oca::trader::Ledger;

static const char *TITLE = "CIP trader";
static const char *DESCRIPTION = "The OCA Coinbase trader: virtual trading results of the CIP day trade top 10";

inline std::string mode_name(const std::string &m) {
  return m == "virtual" ? "Virtual trading" : m == "paper" ? "Paper trading" : m == "live" ? "Live" : m;
}
inline const std::vector<Col> &TRADE_TABLE() {
  static const std::vector<Col> c = {{"Day", "Day", "date"}, {"Product", "Coin", "ticker"}, {"Entry", "Entry", "text"}, {"Exit_Mode", "Exit plan", "text"},
                                     {"Result", "Result", "badge"}, {"Net", "Net $", "money"}, {"Net_Pct", "Net %", "spct"}, {"Fees", "Fees $", "money"},
                                     {"Cost", "Bought $", "money"}, {"Avg_Buy", "Avg buy", "price"}, {"Avg_Sell", "Avg sell", "price"}, {"Exits", "Exits", "text"}};
  return c;
}
inline std::vector<Col> public_trade_table() {
  std::vector<Col> out;
  for(auto &c : TRADE_TABLE()) if(c.key != "Cost" && c.key != "Avg_Buy" && c.key != "Avg_Sell" && c.key != "Exits" && c.key != "Entry") out.push_back(c);
  return out;
}
inline const std::vector<Col> &DAY_TABLE() {
  static const std::vector<Col> c = {{"Day", "Day", "date"}, {"Trades", "Trades", "int"}, {"Wins", "Wins", "int"}, {"Win_Rate", "Win rate", "pct"}, {"Net", "Net $", "money"},
                                     {"Fees", "Fees $", "money"}, {"Cumulative", "Cumulative $", "money"}, {"Note", "Note", "text"}};
  return c;
}
inline const std::vector<Col> &OPEN_TABLE() {
  static const std::vector<Col> c = {{"Product", "Coin", "ticker"}, {"What", "Order", "text"}, {"Size", "Coins", "dec2"}, {"Limit", "Limit", "price"},
                                     {"Stop", "Stop", "price"}, {"Status", "Status", "text"}};
  return c;
}

inline double or0(const Obj *v) { return v && v->kind != Obj::NONE ? v->num() : 0.0; }

inline std::string exits(DayState &st, const std::string &product) {
  std::vector<std::string> out;
  for(auto &p : st.orders) {
    const Obj &o = p.second;
    if(o.get("product")->text() != product || o.get("side")->text() != "SELL" || o.get("status")->text() != "FILLED") continue;
    if(o.get("purpose")->text() == "flatten") out.push_back("flatten");
    else if(or0(o.get("filled_price")) >= or0(o.get("limit_price")) * (1 - 1e-9)) out.push_back("T" + o.get("leg")->text().substr(1));
    else out.push_back("stop");
  }
  std::string j;
  for(size_t i = 0; i < out.size(); i++) j += (i ? ", " : "") + out[i];
  return j;
}

// day_trades: the round trips of one day's ledger and the day's totals (prices: today's last prices, else none)
inline std::vector<Obj> day_trades(const std::string &day, const std::string &path, const std::map<std::string, double> *prices, Obj &total) {
  Ledger ledger(path, []() { return (int64_t)0; });
  DayState st = ledger.state();
  std::vector<Obj> trades;
  py::Sum ns, fs_;
  for(auto &hp : st.holdings) {
    const auto &h = hp.second;
    if(h.bought <= 0) continue;
    double open_qty = h.qty(), last = h.avg_cost();
    if(prices) { auto it = prices->find(hp.first); if(it != prices->end() && it->second) last = it->second; }
    double net = h.realized() + open_qty * (last - h.avg_cost());
    Obj t = Obj::new_dict();
    t.set("Day", Obj::str(day)); t.set("Product", Obj::str(hp.first));
    t.set("Entry", Obj::str(st.entry_modes.count(hp.first) ? st.entry_modes[hp.first] : ""));
    t.set("Exit_Mode", Obj::str(st.exit_modes.count(hp.first) ? st.exit_modes[hp.first] : ""));
    t.set("Result", Obj::str(open_qty ? "Open" : net > 0 ? "Win" : "Loss"));
    t.set("Net", Obj::number(py::round(net, 2))); t.set("Net_Pct", h.cost ? Obj::number(net / h.cost) : Obj::none());
    t.set("Fees", Obj::number(py::round(h.fees, 2))); t.set("Cost", Obj::number(py::round(h.cost, 2)));
    t.set("Avg_Buy", Obj::number(h.avg_cost())); t.set("Avg_Sell", h.sold ? Obj::number(h.proceeds / h.sold) : Obj::none());
    t.set("Exits", Obj::str(exits(st, hp.first)));
    ns.add(t.get("Net")->num()); fs_.add(t.get("Fees")->num());
    trades.push_back(t);
  }
  long long wins = 0, closed = 0;
  for(auto &t : trades) if(t.get("Result")->text() != "Open") { closed++; if(t.get("Result")->text() == "Win") wins++; }
  std::string kill, goal;
  for(auto &r : ledger.records) if(r.get("event") && r.get("event")->text() == "kill") kill = r.get("reason") ? r.get("reason")->pystr() : "None";
  for(auto it = ledger.records.rbegin(); it != ledger.records.rend(); ++it) {
    const Obj *ev = it->get("event"), *stp = it->get("stop");
    if(ev && ev->text() == "goal" && stp && stp->truthy()) { goal = stp->pystr(); break; }
  }
  std::string note;
  bool any_kill = false;
  for(auto &r : ledger.records) if(r.get("event") && r.get("event")->text() == "kill") any_kill = true;
  if(any_kill) note = "kill switch: " + kill;
  if(!goal.empty()) note += (note.empty() ? "" : "; ") + std::string("AGBRF: ") + goal;
  total = Obj::new_dict();
  total.set("Day", Obj::str(day)); total.set("Trades", Obj::integer((long long)trades.size())); total.set("Wins", Obj::integer(wins));
  total.set("Win_Rate", closed ? Obj::number((double)wins / (double)closed) : Obj::none());
  total.set("Net", trades.empty() ? Obj::integer(0) : Obj::number(py::round(ns.value(), 2)));
  total.set("Fees", trades.empty() ? Obj::integer(0) : Obj::number(py::round(fs_.value(), 2)));
  total.set("Note", Obj::str(note));
  return trades;
}

// collect: every trade and every day of the ledgers in mode_dir, oldest first
inline void collect(const std::string &mode_dir, const std::string &today, const std::map<std::string, double> &prices, std::vector<Obj> &trades, std::vector<Obj> &days) {
  std::vector<std::string> paths;
  if(tfs::is_directory(mode_dir)) for(auto &e : tfs::directory_iterator(mode_dir)) if(e.path().extension() == ".jsonl") paths.push_back(e.path().string());
  std::sort(paths.begin(), paths.end());
  double cum = 0.0;          // a plain running float sum, as report.collect
  for(auto &p : paths) {
    std::string day = tfs::path(p).stem().string();
    int y, m, d;
    char tail;
    if(day.size() != 10 || sscanf(day.c_str(), "%4d-%2d-%2d%c", &y, &m, &d, &tail) != 3) continue;
    Obj total;
    std::vector<Obj> t = day_trades(day, p, day == today ? &prices : nullptr, total);
    cum += total.get("Net")->num();
    total.set("Cumulative", Obj::number(py::round(cum, 2)));
    trades.insert(trades.end(), t.begin(), t.end());
    days.push_back(total);
  }
}

inline std::string equity_svg(const std::vector<Obj> &days, double start_cash) {
  if(days.size() < 2) return "";
  std::vector<double> values = {start_cash};
  std::vector<std::string> labels = {"start"};
  for(auto &d : days) { values.push_back(start_cash + d.get("Cumulative")->num()); labels.push_back(d.get("Day")->text().substr(5)); }
  const double w = 760, h = 220, left = 64, right = 12, top = 12, bottom = 28;
  double lo = *std::min_element(values.begin(), values.end()), hi = *std::max_element(values.begin(), values.end());
  double pad = std::max(std::max((hi - lo) * 0.1, start_cash * 0.002), 1.0);
  lo -= pad; hi += pad;
  auto x = [&](size_t i) { return left + (w - left - right) * (double)i / (double)(values.size() - 1); };
  auto y = [&](double v) { return top + (h - top - bottom) * (hi - v) / (hi - lo); };
  std::string pts;
  for(size_t i = 0; i < values.size(); i++) pts += (i ? " " : "") + py::f(x(i), 1) + "," + py::f(y(values[i]), 1);
  size_t step = std::max<size_t>(1, labels.size() / 8);
  std::string ticks;
  for(size_t i = 0; i < labels.size(); i++)
    if(i % step == 0 || i == labels.size() - 1)
      ticks += "<text class=\"oca-pc-label\" x=\"" + py::f(x(i), 1) + "\" y=\"212\" text-anchor=\"" + (i == 0 ? "start" : i == labels.size() - 1 ? "end" : "middle") + "\">" +
               esc_s(labels[i]) + "</text>";
  std::string grid;
  for(int k = 0; k < 4; k++) {
    double v = lo + (hi - lo) * k / 3;
    grid += "<line class=\"oca-eq-grid\" x1=\"64\" x2=\"748\" y1=\"" + py::f(y(v), 1) + "\" y2=\"" + py::f(y(v), 1) + "\"/><text class=\"oca-pc-label\" x=\"58\" y=\"" +
            py::f(y(v) + 4, 1) + "\" text-anchor=\"end\">" + py::comma(v, 0) + "</text>";
  }
  std::string base = "<line class=\"oca-eq-start\" x1=\"64\" x2=\"748\" y1=\"" + py::f(y(start_cash), 1) + "\" y2=\"" + py::f(y(start_cash), 1) + "\"/>";
  return "<svg class=\"oca-pc oca-eq\" viewBox=\"0 0 760 220\" role=\"img\" aria-label=\"Account value by day\">" + grid + base + "<polyline class=\"oca-pc-price\" points=\"" + pts + "\"/>" +
         ticks + "</svg>";
}

inline std::string previous(const Obj *prev) {
  if(!prev || !prev->truthy()) return "";
  std::string days = prev->get("first_day") && prev->get("first_day")->truthy() ? str(prev->get("first_day")) + " to " + str(prev->get("last_day")) + ", " : "";
  const Obj *tr = prev->get("trades");
  return "<dt>Earlier run</dt><dd>" + days + money(prev->get("start_cash")) + " to " + money(prev->get("equity")) + ": " + (tr && tr->truthy() ? str(tr) : "0") +
         " trades, net " + money(prev->get("net")) + " (archived)</dd>\n";
}

inline std::string render(const std::string &mode, const std::vector<Obj> &trades, const std::vector<Obj> &days, const Obj &status, const std::string &generated, bool pub) {
  long long wins = 0, closed = 0;
  for(auto &t : trades) if(t.get("Result")->text() != "Open") { closed++; if(t.get("Result")->text() == "Win") wins++; }
  py::Sum ns, fs_;
  bool all_int = true;
  for(auto &d : days) { ns.add(d.get("Net")->num()); fs_.add(d.get("Fees")->num()); if(d.get("Net")->kind == Obj::FLOAT) all_int = false; }
  double net = ns.value(), fees = fs_.value();
  (void)all_int;
  opt sc = num(status.get("start_cash"));
  double start_cash = sc && *sc ? *sc : 0.0;
  std::string cls = net > 0 ? "oca-up" : net < 0 ? "oca-down" : "";
  const Obj *kp = status.get("kill");
  std::string kill = kp && kp->truthy() ? str(kp) : "clear";
  const Obj *op = status.get("open_orders");
  std::vector<Obj> rows_open = op && op->kind == Obj::LIST ? op->list : std::vector<Obj>();
  const Obj *held = status.get("held");
  std::string held_s;
  if(held && held->kind == Obj::DICT) for(auto &kv : held->dict) held_s += (held_s.empty() ? "" : ", ") + kv.first;
  std::string stats = badge(mode_name(mode), "oca-hold") + badge(kill == "clear" ? std::string("Kill switch clear") : "Kill switch: " + kill, kill == "clear" ? "oca-buy" : "oca-sell");
  std::string win_rate = closed ? pct(opt((double)wins / (double)closed), 0) : NDASH;
  std::vector<Obj> rdays(days.rbegin(), days.rend()), rtrades(trades.rbegin(), trades.rend());
  std::string mn = lower(mode_name(mode));
  const Obj *goal = status.get("goal");
  std::string body = crumbs({{"Coins in play", "../reports/cip_report.inc.html"}, {TITLE, ""}}) + "\n<section class=\"oca-hero\">\n<div>\n<h1>" + esc_s(TITLE) + ": " + esc_s(mn) +
                     "</h1>\n<div class=\"oca-badges\">" + stats + "</div>\n<p class=\"oca-why\">The Coinbase trader takes the CIP day trade top 10 with the OSA SIP risk rules: entries only in\n"
                     "each coin's peak hours, bracket exits at the targets with a stop, everything sold by 23:55 ET, and the AGBRF goal\nsets the risk per trade. " +
                     (mode == "virtual" ? std::string("Virtual trading: simulated fills on Coinbase 5 minute bars with the realistic fill model, Coinbase fees included; no real orders.") : "") +
                     "</p>\n</div>\n<div class=\"oca-hero-side\">\n<span class=\"oca-dt-total " + cls + "\">Net " + money(opt(net)) + "</span>\n<span class=\"oca-muted\">Updated " +
                     esc_s(generated) + "</span>\n</div></section>\n<div class=\"oca-grid\" style=\"margin-top:16px\">\n<section class=\"oca-card\"><h2>Account</h2><dl class=\"oca-kv\">\n<dt>Started with</dt><dd>" +
                     money(opt(start_cash)) + "</dd>\n<dt>Cash now</dt><dd>" + money(status.get("cash")) + "</dd>\n<dt>Net since start</dt><dd>" + money(opt(net)) + " (" +
                     (start_cash ? pct(opt(net / start_cash), 2, true) : NDASH) + ")</dd>\n<dt>Fees paid</dt><dd>" + money(opt(fees)) + "</dd>\n<dt>Trades</dt><dd>" +
                     std::to_string(trades.size()) + " (" + std::to_string(closed) + " closed)</dd>\n<dt>Win rate</dt><dd>" + win_rate + "</dd>\n<dt>Trading days</dt><dd>" +
                     std::to_string(days.size()) + "</dd>\n" + previous(status.get("previous")) + "</dl></section>\n<section class=\"oca-card\"><h2>Today</h2><dl class=\"oca-kv\">\n<dt>Day P&amp;L</dt><dd>" +
                     money(status.get("day_pnl")) + "</dd>\n" + (pub ? std::string("") : "<dt>Holding</dt><dd>" + esc_s(held_s.empty() ? "nothing" : held_s) + "</dd>") +
                     "\n<dt>Open orders</dt><dd>" + std::to_string(rows_open.size()) + "</dd>\n</dl>\n<p class=\"oca-small\">" + (goal && goal->truthy() ? esc(goal) : "") +
                     "</p></section>\n</div>\n" +
                     (days.size() >= 2 ? "<section class=\"oca-card oca-wide\" style=\"margin-top:16px\"><h2>Account value</h2>" + equity_svg(days, start_cash) + "</section>" : "") + "\n" +
                     (pub ? std::string("") : "<h2 style=\"margin-top:22px\">Open now</h2>\n" + sortable_table("oca-trader-open", OPEN_TABLE(), rows_open, "Product", false, false, "No open orders.")) +
                     "\n<h2 style=\"margin-top:22px\">Day by day</h2>\n" + sortable_table("oca-trader-days", DAY_TABLE(), rdays, "Day", true, false, "No trading days yet.") +
                     "\n<h2 style=\"margin-top:22px\">Every trade</h2>\n" + sortable_table("oca-trader-trades", pub ? public_trade_table() : TRADE_TABLE(), rtrades, "Day", true, true, "No trades yet.") +
                     "\n<p class=\"oca-note\">Virtual fills are pessimistic: an order fills only on a closed 5 minute bar after it was placed; a\n"
                     "bar that touches both the stop and the target counts as the stop; stops and the flatten pay the taker fee and\n"
                     "slippage, resting limits the maker fee. Net is after fees. Rules based automation from public market data, not\nfinancial advice.</p>\n" + TABLE_SCRIPT;
  return fragment("trader", body);
}

}  // namespace trader_page
}  // namespace pages
}  // namespace oca

#endif  // __OCA_PAGES_TRADER_PAGE_H__
