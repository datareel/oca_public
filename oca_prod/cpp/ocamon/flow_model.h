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
// flow_model.h: one trader day as lanes, one per coin (oca_trader_flow; OSA's osamon trader_model carried over):
// the orders placed, filled and cancelled, the refusals and mode changes from trading/coinbase/<mode>/<day>.jsonl,
// the 5 minute prices of the coin (var/oca_market/candles/FIVE_MINUTE/<day>/<coin>.jsonl, the main root's), the
// position now (account.json, today only) and the closed trades of the day (screeners/cip/trader/
// cip_trader_trades.csv). Read only. Header only (no wx).
// ----------------------------------------------------------- //
#ifndef __OCAMON_FLOW_MODEL_H__
#define __OCAMON_FLOW_MODEL_H__

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "cockpit_model.h"

namespace ocamon {
namespace flow {

using json = nlohmann::json;
namespace ck = ocamon::cockpit;

// seconds after the ET midnight of a ledger time "YYYY-MM-DDTHH:MM:SS"
inline int sec_of(const std::string &t) {
  if(t.size() < 19) return -1;
  return std::stoi(t.substr(11, 2)) * 3600 + std::stoi(t.substr(14, 2)) * 60 + std::stoi(t.substr(17, 2));
}

struct Mark {             // one thing on a lane's timeline
  int sec = 0;
  std::string kind;       // buy_placed, sell_placed, buy_fill, sell_fill, cancel, refused, mode, flatten, error
  double price = NAN, qty = 0;
  std::string text;
};

struct Lane {
  std::string product, state, entry_mode, exit_mode;
  std::vector<Mark> marks;
  std::vector<std::pair<int, double>> prices;   // (sec, close)
  json levels;                                  // the newest entry_mode levels (Buy_Start, Add_Price, Stop_Exit, Sell_Target_1..)
  double held = 0, bought = 0, sold = 0, buy_cost = 0, sell_value = 0, net = NAN;
  int placed = 0, fills = 0, cancels = 0, refusals = 0, open_orders = 0;
  std::string last_refusal;
  double avg_buy() const { return bought > 0 ? buy_cost / bought : NAN; }
};

struct Day {
  std::string root, main_root, mode, day, path;
  bool exists = false;
  std::vector<Lane> lanes;
  std::vector<ck::Event> events;                // the ledger, oldest first (no cycle_ok)
  json goal;
  int cycles = 0, last_cycle_sec = -1;
};

inline std::vector<std::string> modes(const std::string &root) {
  std::vector<std::string> out;
  std::error_code ec;
  for(auto &e : std::filesystem::directory_iterator(root + "/trading/coinbase", ec)) if(e.is_directory()) out.push_back(e.path().filename().string());
  std::sort(out.begin(), out.end());
  return out;
}

inline std::vector<std::string> days(const std::string &root, const std::string &mode) {
  std::vector<std::string> out;
  std::error_code ec;
  for(auto &e : std::filesystem::directory_iterator(root + "/trading/coinbase/" + mode, ec)) {
    std::string n = e.path().filename().string();
    if(n.size() == 16 && n.substr(10) == ".jsonl") out.push_back(n.substr(0, 10));
  }
  std::sort(out.rbegin(), out.rend());
  return out;
}

// upto: replay the day to this second (-1 = all of it)
inline Day load(const std::string &main_root, const std::string &root, const std::string &mode, const std::string &day,
                const std::string &today, int upto = -1) {
  Day d;
  d.root = root; d.main_root = main_root; d.mode = mode; d.day = day;
  d.path = root + "/trading/coinbase/" + mode + "/" + day + ".jsonl";
  std::map<std::string, Lane> lanes;
  std::map<std::string, json> intents;            // client order id -> intent
  std::map<std::string, std::string> last_status;
  std::ifstream in(d.path);
  d.exists = (bool)in;
  std::string line;
  while(std::getline(in, line)) {
    json e;
    try { e = ck::parse_line(line); } catch(...) { continue; }
    std::string ev = ck::str(e, "event"), t = ck::str(e, "time");
    int sec = sec_of(t);
    if(upto >= 0 && sec > upto) break;
    if(ev == "cycle_ok") { d.cycles++; d.last_cycle_sec = sec; continue; }
    if(ev == "goal") { d.goal = e; continue; }
    std::string prod = ck::str(e, "product");
    if(ev == "placed" || ev == "previewed") {
      const json &it = e.contains("intent") ? e["intent"] : e;
      prod = ck::str(it, "product");
      intents[ck::str(it, "client_order_id")] = it;
      Lane &l = lanes[prod];
      l.product = prod;
      l.placed++;
      Mark m;
      m.sec = sec; m.kind = ck::str(it, "side") == "SELL" ? "sell_placed" : "buy_placed";
      m.price = ck::num(it, "limit_price", ck::num(it, "stop_price", NAN));
      m.qty = ck::num(it, "base_size");
      m.text = ck::str(it, "side") + " " + ck::str(it, "order_type") + " " + ck::str(it, "leg") + " " + ck::str(it, "purpose") +
               (ev == "previewed" ? " (preview)" : "");
      l.marks.push_back(m);
    } else if(ev == "status") {
      std::string id = ck::str(e, "client_order_id"), st = ck::str(e, "status");
      if(last_status[id] == st) continue;
      last_status[id] = st;
      Lane &l = lanes[prod];
      l.product = prod;
      const json &it = intents.count(id) ? intents[id] : json::object();
      bool sell = ck::str(it, "side") == "SELL";
      if(st == "FILLED" || ck::num(e, "filled_qty") > 0) {
        double q = ck::num(e, "filled_qty"), p = ck::num(e, "filled_price", NAN);
        Mark m;
        m.sec = sec; m.kind = sell ? "sell_fill" : "buy_fill"; m.price = p; m.qty = q;
        m.text = std::string(sell ? "SOLD " : "BOUGHT ") + ck::str(e, "filled_qty") + " @ " + ck::str(e, "filled_price") + " (" + ck::str(it, "leg") + ")";
        l.marks.push_back(m);
        l.fills++;
        if(!std::isnan(p)) {
          if(sell) { l.sold += q; l.sell_value += q * p; } else { l.bought += q; l.buy_cost += q * p; }
        }
      } else if(st == "CANCELLED" || st == "EXPIRED" || st == "FAILED") {
        Mark m;
        m.sec = sec; m.kind = "cancel"; m.price = ck::num(it, "limit_price", NAN);
        m.text = st + " " + ck::str(it, "side") + " " + ck::str(it, "leg");
        l.marks.push_back(m);
        l.cancels++;
      }
    } else if(ev == "refused") {
      Lane &l = lanes[prod];
      l.product = prod;
      l.refusals++;
      l.last_refusal = ck::str(e, "reason");
      Mark m;
      m.sec = sec; m.kind = "refused"; m.text = l.last_refusal;
      l.marks.push_back(m);
    } else if(ev == "entry_mode" || ev == "exit_mode") {
      Lane &l = lanes[prod];
      l.product = prod;
      std::string mode_text = ck::str(e, "mode");
      if(mode_text.empty()) mode_text = ck::str(e, ev == "entry_mode" ? "entry_mode" : "exit_mode");
      (ev == "entry_mode" ? l.entry_mode : l.exit_mode) = mode_text;
      if(e.contains("levels") && e["levels"].is_object()) l.levels = e["levels"];
      Mark m;
      m.sec = sec; m.kind = "mode"; m.text = ev + " " + mode_text;
      l.marks.push_back(m);
    } else if(ev == "gate_flag") {
      Lane &l = lanes[prod];
      l.product = prod;
      Mark m;
      m.sec = sec; m.kind = "gate"; m.price = ck::num(e, "price", NAN); m.text = ck::str(e, "reason");
      l.marks.push_back(m);
    } else if(ev == "flattened") {
      for(auto &kv : lanes) { Mark m; m.sec = sec; m.kind = "flatten"; m.text = "flattened"; kv.second.marks.push_back(m); }
    } else if(ev.find("error") != std::string::npos || ev == "rejected") {
      if(!prod.empty()) { Lane &l = lanes[prod]; l.product = prod; Mark m; m.sec = sec; m.kind = "error"; m.text = e.dump().substr(0, 200); l.marks.push_back(m); }
    }
    if(ev != "status" || ck::num(e, "filled_qty") > 0 || ck::str(e, "status") != "OPEN") {
      ck::Event r;
      r.time = t.size() >= 19 ? t.substr(11, 8) : t; r.event = ev; r.product = prod;
      json rest = e;
      rest.erase("time"); rest.erase("event"); rest.erase("product");
      r.text = rest.dump();
      if(r.text.size() > 300) r.text = r.text.substr(0, 300) + "...";
      d.events.push_back(r);
    }
  }
  // open orders and the position now (today, the whole day only)
  if(day == today && upto < 0) {
    json acct = ck::read_json(root + "/trading/coinbase/" + mode + "/account.json");
    if(acct.is_object()) {
      if(acct.contains("positions") && acct["positions"].is_object())
        for(auto &kv : acct["positions"].items()) {
          double q = kv.value().is_number() ? kv.value().get<double>() : 0;
          if(q > 0) { Lane &l = lanes[kv.key()]; l.product = kv.key(); l.held = q; }
        }
      if(acct.contains("orders") && acct["orders"].is_object())
        for(auto &kv : acct["orders"].items()) {
          std::string st = ck::str(kv.value(), "status");
          if(st == "OPEN" || st == "PENDING" || st == "QUEUED") { Lane &l = lanes[ck::str(kv.value(), "product")]; l.product = ck::str(kv.value(), "product"); l.open_orders++; }
        }
    }
  }
  // the closed trades of the day
  json sum = ck::read_json(root + "/screeners/cip/trader/cip_trader.json");
  if(sum.is_object() && ck::str(sum, "mode") == mode)
    for(auto &r : ck::read_csv(root + "/screeners/cip/trader/cip_trader_trades.csv"))
      if(r["Day"] == day && lanes.count(r["Product"])) {
        Lane &l = lanes[r["Product"]];
        l.net = (std::isnan(l.net) ? 0 : l.net) + ck::fnum(r["Net"]);
      }
  for(auto &kv : lanes) {
    Lane &l = kv.second;
    if(l.product.empty()) continue;
    l.state = l.held > 0 ? (l.sold > 0 ? "Exiting" : "Held") : l.open_orders ? "Working" : l.fills ? "Closed" : l.placed ? "Cancelled" : "Refused";
    // the prices of the day (the main root's market cache)
    std::ifstream pin(main_root + "/var/oca_market/candles/FIVE_MINUTE/" + day + "/" + l.product + ".jsonl");
    std::string pl;
    while(std::getline(pin, pl)) {
      json c;
      try { c = ck::parse_line(pl); } catch(...) { continue; }
      std::string st = ck::str(c, "start");      // UTC: 2026-11-19T05:00:00Z
      if(st.size() < 19 || !c.contains("close") || !c["close"].is_number()) continue;
      int64_t days = oca::clock::days_from_civil(std::stoi(st.substr(0, 4)), (unsigned)std::stoi(st.substr(5, 2)), (unsigned)std::stoi(st.substr(8, 2)));
      int64_t utc = days * 86400 + std::stoi(st.substr(11, 2)) * 3600 + std::stoi(st.substr(14, 2)) * 60;
      oca::clock::Local et = oca::clock::to_et(utc + 300);     // the bar's close time
      if(et.date() != day) continue;
      int sec = et.hour * 3600 + et.minute * 60;
      if(upto >= 0 && sec > upto) break;
      l.prices.push_back({sec, c["close"].get<double>()});
    }
    d.lanes.push_back(l);
  }
  auto rank = [](const std::string &s) { return s == "Held" ? 0 : s == "Exiting" ? 1 : s == "Working" ? 2 : s == "Closed" ? 3 : s == "Cancelled" ? 4 : 5; };
  std::stable_sort(d.lanes.begin(), d.lanes.end(), [&](const Lane &a, const Lane &b) {
    return rank(a.state) != rank(b.state) ? rank(a.state) < rank(b.state) : a.product < b.product;
  });
  return d;
}

}  // namespace flow
}  // namespace ocamon

#endif  // __OCAMON_FLOW_MODEL_H__
