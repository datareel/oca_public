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
// agbrf.h: AGBRF, the adjustable goal based risk factor (oca_public python/oca_trader/agbrf.py's twin): risk per
// trade and when to stop, from an earnings goal for a period (daily, weekly, monthly, yearly). Crypto trades every
// day, so every calendar day is a trading day. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_AGBRF_H__
#define __OCA_TRADER_AGBRF_H__

#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "ledger.h"
#include "oca_clock.h"
#include "py_fmt.h"
#include "pyobj.h"
#include "trade_settings.h"

namespace oca {
namespace trader {

inline std::string period_name(const std::string &p) {
  return p == "daily" ? "day" : p == "weekly" ? "week" : p == "monthly" ? "month" : "year";
}

// The first and last day of the goal period holding `day` (local days since 1970-01-01)
inline std::pair<int64_t, int64_t> period_bounds(int64_t day, const std::string &period) {
  if(period == "daily") return {day, day};
  if(period == "weekly") { int64_t s = day - clock::weekday_of_days(day); return {s, s + 6}; }
  int y; unsigned m, d;
  clock::civil_from_days(day, y, m, d);
  if(period == "monthly") {
    int64_t s = clock::days_from_civil(y, m, 1);
    int ny = m == 12 ? y + 1 : y;
    unsigned nm = m == 12 ? 1 : m + 1;
    return {s, clock::days_from_civil(ny, nm, 1) - 1};
  }
  if(period == "yearly") return {clock::days_from_civil(y, 1, 1), clock::days_from_civil(y, 12, 31)};
  throw TradeConfigError("unknown goal period '" + period + "' (use daily, weekly, monthly, yearly)");
}

inline long long n_days(int64_t a, int64_t b) { return b >= a ? b - a + 1 : 0; }

inline double edge(const TradeSettings &s) { double w = s.goal_win_rate; return w * s.goal_reward_risk - (1 - w); }
inline double pmin(double a, double b) { return b < a ? b : a; }
inline double pmax(double a, double b) { return b > a ? b : a; }

inline double adjusted_goal(const TradeSettings &s, double capital) {
  double base = s.goal_base_capital;
  double ratio = base > 0 ? pmin(1.0, capital / base) : 1.0;
  return s.goal_amount * pmax(0.0, ratio);
}
inline double carry_out(const TradeSettings &s, double pnl, double target) {
  double cap = s.goal_amount * s.goal_max_carryover_pct / 100;
  return pmax(0.0, pmin(pnl - target, cap));
}
inline double risk_cap(const TradeSettings &s, double capital) {
  return pmax(0.0, pmin(s.max_risk_per_trade, capital * s.goal_max_risk_pct / 100));
}
inline std::pair<double, std::string> risk_for(const TradeSettings &s, double need, long long entries_left, double capital) {
  double cap = risk_cap(s, capital);
  double raw = need > 0 ? need / ((double)std::max(1LL, entries_left) * edge(s)) : 0.0;
  if(raw > cap) return {py::round(cap, 2), "capped"};
  if(raw < s.goal_min_risk) return {py::round(pmin(s.goal_min_risk, cap), 2), "floor"};
  return {py::round(raw, 2), ""};
}

struct History { double capital = 0, carry_in = 0, period_pnl = 0; bool capital_int = false; };

// fold: past day P/L (local day -> dollars) into the goal history
inline History fold(const std::map<int64_t, double> &day_pnls, int64_t today, const TradeSettings &s) {
  int64_t start;
  if(!s.goal_start.empty()) {
    start = clock::days_from_civil(std::stoi(s.goal_start.substr(0, 4)), (unsigned)std::stoi(s.goal_start.substr(5, 2)),
                                   (unsigned)std::stoi(s.goal_start.substr(8, 2)));
  } else {
    start = today;
    bool any = false;
    for(auto &kv : day_pnls) if(kv.first < today && (!any || kv.first < start)) { start = kv.first; any = true; }
  }
  double capital = s.goal_base_capital, carry = 0.0, period_pnl = 0.0;
  int64_t current = period_bounds(today, s.goal_period).first;
  bool have_open = false;
  int64_t open_start = 0;
  double goal = adjusted_goal(s, capital);
  auto close = [&]() {
    double target = pmax(0.0, goal - carry);
    double out = carry_out(s, period_pnl, target);
    carry = out; period_pnl = 0.0;
  };
  for(int64_t d = start; d <= today - 1; d++) {
    int64_t ps = period_bounds(d, s.goal_period).first;
    if(have_open && ps != open_start) close();
    open_start = ps; have_open = true;
    goal = adjusted_goal(s, capital);
    auto it = day_pnls.find(d);
    double v = it != day_pnls.end() ? it->second : 0.0;
    capital += v;
    period_pnl += v;
  }
  if(have_open && open_start != current) close();
  History h;
  h.capital_int = s.is_int("goal_base_capital") && start > today - 1;      // no past day added a float
  h.capital = py::round(capital, 2); h.carry_in = py::round(carry, 2); h.period_pnl = py::round(period_pnl, 2);
  return h;
}

// date -> realized P/L of each past day's ledger in a mode directory
inline std::map<int64_t, double> ledger_day_pnls(const std::string &mode_dir, int64_t before) {
  std::map<int64_t, double> out;
  if(!std::filesystem::is_directory(mode_dir)) return out;
  std::vector<std::string> files;
  for(auto &e : std::filesystem::directory_iterator(mode_dir))
    if(e.path().extension() == ".jsonl") files.push_back(e.path().string());
  std::sort(files.begin(), files.end());
  for(auto &f : files) {
    std::string stem = std::filesystem::path(f).stem().string();
    int y, m, d;
    char extra;
    if(stem.size() != 10 || sscanf(stem.c_str(), "%4d-%2d-%2d%c", &y, &m, &d, &extra) != 3) continue;
    int64_t day = clock::days_from_civil(y, (unsigned)m, (unsigned)d);
    if(day < before) out[day] = Ledger(f, []() { return (int64_t)0; }).state().day_pnl();
  }
  return out;
}

struct GoalPlan {
  std::string period, period_start;
  double goal_amount = 0, capital = 0, goal = 0, carry_in = 0, target = 0, period_pnl = 0, remaining = 0;
  long long days_left = 0;
  double day_target = 0, today_pnl = 0;
  bool today_pnl_int = false, goal_amount_int = false, capital_int = false;        // the day P/L is the int 0 in Python when nothing was held today
  long long entries_today = 0, entries_left = 0;
  double risk_per_trade = 0;
  std::string risk_bound, stop, stop_kind;
  bool cancels_working() const { return !stop.empty() && stop_kind != "entries"; }
  Obj record() const {
    Obj o = Obj::new_dict();
    o.set("period", Obj::str(period)); o.set("period_start", Obj::str(period_start)); o.set("goal_amount", goal_amount_int ? Obj::integer((long long)goal_amount) : Obj::number(goal_amount));
    o.set("capital", capital_int ? Obj::integer((long long)capital) : Obj::number(capital)); o.set("goal", Obj::number(goal)); o.set("carry_in", Obj::number(carry_in));
    o.set("target", Obj::number(target)); o.set("period_pnl", Obj::number(period_pnl)); o.set("remaining", Obj::number(remaining));
    o.set("days_left", Obj::integer(days_left)); o.set("day_target", Obj::number(day_target)); o.set("today_pnl", today_pnl_int ? Obj::integer((long long)today_pnl) : Obj::number(today_pnl));
    o.set("entries_today", Obj::integer(entries_today)); o.set("entries_left", Obj::integer(entries_left));
    o.set("risk_per_trade", Obj::number(risk_per_trade)); o.set("risk_bound", Obj::str(risk_bound)); o.set("stop", Obj::str(stop));
    o.set("stop_kind", Obj::str(stop_kind));
    return o;
  }
  std::string summary() const {
    std::string name = period_name(period);
    std::string head = "AGBRF " + name + " goal " + py::f(goal, 2) + " (target " + py::f(target, 2) + " after " + py::f(carry_in, 2) +
                       " carried), " + name + " P/L " + py::f(period_pnl, 2) + ", " + py::f(remaining, 2) + " to go in " +
                       std::to_string(days_left) + " day(s); today " + py::f(today_pnl, 2) + " of " + py::f(day_target, 2);
    if(!stop.empty()) return head + "; no new trades: " + stop;
    std::string bound = risk_bound.empty() ? "" : " (" + risk_bound + ")";
    return head + "; risk " + py::f(risk_per_trade, 2) + "/trade" + bound + ", entries left today " + std::to_string(entries_left);
  }
};

inline std::pair<double, long long> day_target(const TradeSettings &s, double goal, double remaining_at_open, int64_t today) {
  auto pb = period_bounds(today, s.goal_period);
  long long left = n_days(today, pb.second);
  if(!left) left = 1;
  if(remaining_at_open <= 0) return {0.0, left};
  double even = goal / (double)std::max(1LL, n_days(pb.first, pb.second));
  return {pmin(remaining_at_open / (double)left, even * s.goal_max_day_multiple), left};
}

inline GoalPlan plan(const TradeSettings &s, int64_t today, const History &h, double today_pnl, long long entries_today) {
  if(s.goal_period != "daily" && s.goal_period != "weekly" && s.goal_period != "monthly" && s.goal_period != "yearly")
    throw TradeConfigError("unknown goal period '" + s.goal_period + "' (use daily, weekly, monthly, yearly)");
  if(edge(s) <= 0)
    throw TradeConfigError("win rate " + py::repr(s.goal_win_rate) + " with reward:risk " + py::repr(s.goal_reward_risk) +
                           " has no edge: every trade loses on average, so no risk can reach a goal");
  double capital = h.capital, goal = adjusted_goal(s, capital), target = pmax(0.0, goal - h.carry_in);
  double remaining_open = target - h.period_pnl;
  auto dt = day_target(s, goal, remaining_open, today);
  double share = dt.first;
  long long left = dt.second;
  double remaining = remaining_open - today_pnl;
  long long entries_left = std::max(0LL, s.goal_trades_per_day - entries_today);
  auto rf = risk_for(s, share - today_pnl, entries_left, capital + today_pnl);
  std::string name = period_name(s.goal_period);
  auto pb = period_bounds(today, s.goal_period);
  std::string stop, kind;
  double floor = s.goal_base_capital * s.goal_min_capital_pct / 100;
  if(capital + today_pnl < floor) {
    stop = "capital " + py::f(capital + today_pnl, 2) + " is under the floor " + py::f(floor, 2) + " (" + py::f(s.goal_min_capital_pct, 0) +
           "% of " + py::f(s.goal_base_capital, 2) + ")";
    kind = "capital";
  } else if(remaining <= 0) {
    stop = name + " goal met; trading resumes " + clock::day_string(pb.second + 1); kind = "goal";
  } else if(s.goal_period != "daily" && s.goal_stop_on_day_target && today_pnl >= share) {
    stop = "today's target " + py::f(share, 2) + " met; trading resumes " + clock::day_string(today + 1); kind = "day_target";
  } else if(entries_left <= 0) {
    stop = std::to_string(s.goal_trades_per_day) + " entries today (overtrading guard)"; kind = "entries";
  }
  GoalPlan g;
  g.period = s.goal_period; g.period_start = clock::day_string(pb.first); g.goal_amount = s.goal_amount;
  g.capital = py::round(capital + today_pnl, 2); g.goal = py::round(goal, 2); g.carry_in = h.carry_in; g.target = py::round(target, 2);
  g.period_pnl = py::round(h.period_pnl + today_pnl, 2); g.remaining = py::round(remaining, 2); g.days_left = left;
  g.day_target = py::round(share, 2); g.today_pnl = py::round(today_pnl, 2); g.entries_today = entries_today;
  g.entries_left = entries_left; g.risk_per_trade = stop.empty() ? rf.first : 0.0; g.risk_bound = stop.empty() ? rf.second : "";
  g.stop = stop; g.stop_kind = kind;
  return g;
}

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_AGBRF_H__
