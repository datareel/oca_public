// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/24/2026
// Date Last Modified: 11/24/2026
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
// scoreboard.h: the nightly core scoreboard (owner 11/23-24: run cores with different strategies, see every day how
// each does in the current market, and adjust the PROD core; OSA's plan C4). oca_public python/oca_cores/scoreboard.py's
// twin, byte for byte in scoreboard.json.
//
// For every core of the registry (production first, then by name): the core's trader days
// (screeners/cip/trader/cip_trader_days.csv: Day, Trades, Wins, Net, Fees) and the regime of each day
// (var/oca_market/regime_history.jsonl of the main root); overall, last 10 and 20 days and the days in the current
// regime: days, trades, wins, win_rate, net, fees, expectancy (net per trade), the worst drawdown of the cumulative net.
// A non-production core is a promote candidate with 30+ trades in the current regime and a better expectancy there
// than production. An AI core's cost (agent/<day>/costs.jsonl) and its net after it are on every row; with
// agent.kill_if_net_negative_days cost days in a row under the AI cost, apply_kills writes the core's agent/KILL.
// Output $OCA_DATA/var/oca_scoreboard/scoreboard.json (main root). Promotion stays the owner's call.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CORES_SCOREBOARD_H__
#define __OCA_CORES_SCOREBOARD_H__

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "py_fmt.h"
#include "py_json.h"
#include "pyobj.h"
#include "registry.h"

namespace oca {
namespace cores {
namespace scoreboard {

using py::Obj;

static const long long MIN_TRADES = 30;

struct Day { std::string day; long long trades = 0, wins = 0; double net = 0, fees = 0; };

inline double num_of(const std::string &v) {       // float(v), 0.0 when not a number (or NaN)
  std::string s = v;
  while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
  if(s.empty()) return 0.0;
  char *end = nullptr;
  double x = std::strtod(s.c_str(), &end);
  if(!end || *end) return 0.0;
  return x == x ? x : 0.0;
}

inline std::vector<std::vector<std::string>> csv_rows(const std::string &text) {
  std::vector<std::vector<std::string>> out;
  std::vector<std::string> row;
  std::string f;
  bool q = false, any = false;
  for(size_t i = 0; i < text.size(); i++) {
    char c = text[i];
    if(q) {
      if(c == '"') { if(i + 1 < text.size() && text[i + 1] == '"') { f += '"'; i++; } else q = false; }
      else f += c;
      continue;
    }
    if(c == '"') { q = true; any = true; }
    else if(c == ',') { row.push_back(f); f.clear(); any = true; }
    else if(c == '\n' || c == '\r') {
      if(c == '\r' && i + 1 < text.size() && text[i + 1] == '\n') i++;
      if(any || !f.empty()) { row.push_back(f); out.push_back(row); }
      row.clear(); f.clear(); any = false;
    } else { f += c; any = true; }
  }
  if(any || !f.empty()) { row.push_back(f); out.push_back(row); }
  return out;
}

inline std::vector<Day> read_days(const std::string &root) {
  std::vector<Day> out;
  std::ifstream in(root + "/screeners/cip/trader/cip_trader_days.csv", std::ios::binary);
  if(!in) return out;
  std::stringstream ss;
  ss << in.rdbuf();
  auto rows = csv_rows(ss.str());
  if(rows.empty()) return out;
  auto col = [&](const char *k) { for(size_t i = 0; i < rows[0].size(); i++) if(rows[0][i] == k) return (long)i; return -1L; };
  long cd = col("Day"), ct = col("Trades"), cw = col("Wins"), cn = col("Net"), cf = col("Fees");
  for(size_t r = 1; r < rows.size(); r++) {
    auto get = [&](long c) { return c >= 0 && (size_t)c < rows[r].size() ? rows[r][c] : std::string(); };
    std::string day = get(cd);
    while(!day.empty() && isspace((unsigned char)day.back())) day.pop_back();
    while(!day.empty() && isspace((unsigned char)day.front())) day.erase(0, 1);
    if(day.size() != 10) continue;
    out.push_back({day, (long long)num_of(get(ct)), (long long)num_of(get(cw)), num_of(get(cn)), num_of(get(cf))});
  }
  std::stable_sort(out.begin(), out.end(), [](const Day &a, const Day &b) { return a.day < b.day; });
  return out;
}

inline std::vector<std::pair<std::string, std::string>> regime_days(const std::string &main) {
  std::vector<std::pair<std::string, std::string>> out;
  std::ifstream in(main + "/var/oca_market/regime_history.jsonl");
  std::string line;
  while(std::getline(in, line)) {
    Obj r;
    try { r = py::loads(line); } catch(...) { continue; }
    if(r.kind != Obj::DICT) continue;
    const Obj *ld = r.get("last_date"), *st = r.get("state");
    if(ld && ld->kind == Obj::STR && st && st->kind == Obj::STR) out.push_back({ld->s, st->s});
  }
  return out;
}

inline std::string regime_on(const std::string &day, const std::vector<std::pair<std::string, std::string>> &days) {
  std::string best;
  for(auto &x : days) if(x.first <= day) best = x.second;
  return best;
}

// {day: the AI agent's cost that day} from cores/<core>/agent/<day>/costs.jsonl (11/25: an AI core pays for itself)
inline std::map<std::string, double> ai_costs(const std::string &root) {
  std::map<std::string, double> out;
  std::string base = root + "/agent";
  std::error_code ec;
  if(!std::filesystem::is_directory(base, ec)) return out;
  std::vector<std::string> names;
  for(auto &e : std::filesystem::directory_iterator(base, ec)) names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  for(auto &day : names) {
    std::string p = base + "/" + day + "/costs.jsonl";
    if(day.size() != 10 || !std::filesystem::is_regular_file(p, ec)) continue;
    std::ifstream in(p, std::ios::binary);
    std::string line;
    double total = 0.0;
    while(std::getline(in, line)) {
      if(!line.empty() && line.back() == '\r') line.pop_back();
      Obj r;
      try { r = py::loads(line); } catch(...) { continue; }
      if(r.kind != Obj::DICT) continue;
      const Obj *v = r.get("cost_usd");
      if(v && (v->kind == Obj::INT || v->kind == Obj::FLOAT)) total += v->num();
    }
    out[day] = total;
  }
  return out;
}

inline double cost_on(const std::map<std::string, double> &costs, const std::string &day) { auto it = costs.find(day); return it == costs.end() ? 0.0 : it->second; }

// cost days in a row, newest first, where the day's net was under its AI cost
inline long long net_negative_run(const std::vector<Day> &days, const std::map<std::string, double> &costs) {
  long long n = 0;
  for(size_t i = days.size(); i-- > 0;) {
    double c = cost_on(costs, days[i].day);
    if(c <= 0) continue;
    if(days[i].net < c) n++;
    else break;
  }
  return n;
}

inline Obj stats(const std::vector<Day> &days, const std::map<std::string, double> &costs = {}) {
  long long trades = 0, wins = 0;
  py::Sum net, fees, cost;
  double cum = 0, peak = 0, worst = 0;
  for(auto &d : days) {
    trades += d.trades; wins += d.wins; net.add(d.net); fees.add(d.fees); cost.add(cost_on(costs, d.day));
    cum += d.net; peak = std::max(peak, cum); worst = std::min(worst, cum - peak);
  }
  double n = py::round(net.value(), 2);
  Obj o = Obj::new_dict();
  o.set("days", Obj::integer((long long)days.size())); o.set("trades", Obj::integer(trades)); o.set("wins", Obj::integer(wins));
  o.set("win_rate", trades ? Obj::number(py::round((double)wins / (double)trades, 4)) : Obj::none());
  o.set("net", Obj::number(n)); o.set("fees", Obj::number(py::round(fees.value(), 2)));
  o.set("expectancy", trades ? Obj::number(py::round(n / (double)trades, 2)) : Obj::none());
  o.set("max_drawdown", Obj::number(py::round(worst, 2)));
  o.set("ai_cost", Obj::number(py::round(cost.value(), 2)));
  o.set("net_after_ai", Obj::number(py::round(n - cost.value(), 2)));
  return o;
}

inline std::vector<Day> tail(const std::vector<Day> &v, size_t k) { return std::vector<Day>(v.size() > k ? v.end() - k : v.begin(), v.end()); }

inline Obj build(const std::string &main, const std::string &current_in, bool have_current) {
  json reg = load_registry(main);
  std::string prod = production(reg), current = current_in;
  bool have = have_current;
  if(!have) {
    try {
      std::ifstream in(main + "/var/oca_market/regime.json", std::ios::binary);
      std::stringstream ss;
      ss << in.rdbuf();
      Obj r = py::loads(ss.str());
      const Obj *st = r.kind == Obj::DICT ? r.get("state") : nullptr;
      if(st && st->kind == Obj::STR) { current = st->s; have = true; }
    } catch(...) {}
  }
  auto rdays = regime_days(main);
  std::vector<std::string> names{prod};
  for(auto &n : core_names(reg)) if(n != prod) names.push_back(n);
  Obj cores = Obj::new_list();
  for(auto &name : names) {
    std::string root = core_root(main, name, reg);
    auto days = read_days(root);
    auto costs = ai_costs(root);
    std::vector<Day> in_regime;
    for(auto &d : days) if(have && regime_on(d.day, rdays) == current) in_regime.push_back(d);
    Obj c = Obj::new_dict();
    c.set("core", Obj::str(name)); c.set("production", Obj::boolean(name == prod));
    c.set("all", stats(days, costs)); c.set("last10", stats(tail(days, 10), costs)); c.set("last20", stats(tail(days, 20), costs));
    c.set("regime", stats(in_regime, costs));
    json ag = json::object();
    try { json m = manifest(main, name, reg); if(m.contains("agent") && m["agent"].is_object()) ag = m["agent"]; } catch(const CoreError &) {}
    long long run = net_negative_run(days, costs);
    bool kill = ag.contains("kill_if_net_negative_days") && ag["kill_if_net_negative_days"].is_number_integer() &&
                ag["kill_if_net_negative_days"].get<long long>() > 0 && run >= ag["kill_if_net_negative_days"].get<long long>();
    c.set("ai_negative_days", Obj::integer(run));
    c.set("auto_kill", Obj::boolean(kill));
    cores.push(c);
  }
  const Obj *pe = cores.list[0].get("regime")->get("expectancy");
  for(auto &c : cores.list) {
    const Obj *rg = c.get("regime"), *e = rg->get("expectancy");
    bool cand = !c.get("production")->truthy() && rg->get("trades")->i >= MIN_TRADES && !e->is_none() && !pe->is_none() && e->num() > pe->num();
    c.set("promote_candidate", Obj::boolean(cand));
  }
  Obj b = Obj::new_dict();
  b.set("regime", have ? Obj::str(current) : Obj::none()); b.set("min_trades", Obj::integer(MIN_TRADES)); b.set("cores", cores);
  return b;
}

inline std::string summary(const Obj &b) {
  std::string parts;
  for(auto &c : b.get("cores")->list) {
    const Obj *a = c.get("all");
    parts += (parts.empty() ? "" : "; ") + c.get("core")->s + (c.get("production")->truthy() ? " (PROD)" : "") + " " +
             std::to_string(a->get("trades")->i) + " trades, net " + py::f(a->get("net")->num(), 2) +
             (a->get("ai_cost")->num() != 0 ? " (AI cost " + py::f(a->get("ai_cost")->num(), 2) + ", net after " + py::f(a->get("net_after_ai")->num(), 2) + ")" : "") +
             (c.get("promote_candidate")->truthy() ? ", PROMOTE?" : "") + (c.get("auto_kill")->truthy() ? ", AUTO-KILLED" : "");
  }
  const Obj *rg = b.get("regime");
  return "OCA cores (" + (rg->is_none() || rg->s.empty() ? std::string("no regime") : rg->s) + "): " + parts;
}

// writes cores/<core>/agent/KILL for each auto_kill core without one (the agent stops; held positions keep their stops
// and targets); returns the names killed now
inline std::vector<std::string> apply_kills(const std::string &main, const Obj &b) {
  json reg = load_registry(main);
  std::vector<std::string> out;
  for(auto &c : b.get("cores")->list) {
    if(!c.get("auto_kill")->truthy()) continue;
    std::string p = core_root(main, c.get("core")->s, reg) + "/agent/KILL";
    std::error_code ec;
    if(std::filesystem::exists(p, ec)) continue;
    std::filesystem::create_directories(std::filesystem::path(p).parent_path());
    std::ofstream f(p, std::ios::binary);
    f << "auto-kill: " << c.get("ai_negative_days")->i << " cost days in a row with the net under the AI cost (scoreboard)\n";
    out.push_back(c.get("core")->s);
  }
  return out;
}

inline std::string write(const std::string &main, const Obj &b) {
  std::string d = main + "/var/oca_scoreboard";
  std::filesystem::create_directories(d);
  std::string p = d + "/scoreboard.json";
  { std::ofstream f(p + ".tmp", std::ios::binary); f << b.dumps(1) << "\n"; }
  std::filesystem::rename(p + ".tmp", p);
  return p;
}

// books (11/30, the profit push): every trading book of every core marked to market, so the shorts and the TAM / FAM
// holds count next to CIP: equity = cash + each spot / hold position at its account's last price (a futures position
// open at the time counts at its entry: the shorts flatten every night); net = equity - start_cash, then the AI cost.
// Its own file, var/oca_scoreboard/books.json, so scoreboard.json stays the Python twin's byte for byte.
static const char *const BOOKS[] = {"virtual", "virtual_futures", "virtual_tam", "virtual_fam"};

inline Obj book_of(const std::string &dir) {
  std::ifstream in(dir + "/account.json", std::ios::binary);
  if(!in) return Obj::none();
  json a;
  try { a = json::parse(in); } catch(...) { return Obj::none(); }
  if(!a.is_object()) return Obj::none();
  auto n = [](const json &v) { return v.is_number() ? v.get<double>() : 0.0; };
  double start = a.contains("start_cash") ? n(a["start_cash"]) : 0.0, cash = a.contains("cash") ? n(a["cash"]) : 0.0, marked = 0.0;
  long long open = 0, unpriced = 0;
  if(a.contains("positions") && a["positions"].is_object())
    for(auto it = a["positions"].begin(); it != a["positions"].end(); ++it) {
      if(it->is_object()) { if(it->contains("contracts") && n((*it)["contracts"]) != 0) open++; continue; }
      double q = n(*it);
      if(std::fabs(q) < 1e-9) continue;     // dust (control_1123's O-USD 4.5e-13)
      open++;
      const json *l = a.contains("last") && a["last"].contains(it.key()) ? &a["last"][it.key()] : nullptr;
      if(l && l->contains("price") && n((*l)["price"]) > 0) marked += q * n((*l)["price"]);
      else unpriced++;
    }
  Obj b = Obj::new_dict();
  b.set("start_cash", Obj::number(py::round(start, 2))); b.set("cash", Obj::number(py::round(cash, 2)));
  b.set("marked", Obj::number(py::round(marked, 2))); b.set("equity", Obj::number(py::round(cash + marked, 2)));
  b.set("net", Obj::number(py::round(cash + marked - start, 2))); b.set("open", Obj::integer(open)); b.set("unpriced", Obj::integer(unpriced));
  return b;
}

inline Obj books(const std::string &main) {
  json reg = load_registry(main);
  std::string prod = production(reg);
  std::vector<std::string> names{prod};
  for(auto &n : core_names(reg)) if(n != prod) names.push_back(n);
  Obj cores = Obj::new_list();
  for(auto &name : names) {
    std::string root = core_root(main, name, reg);
    Obj c = Obj::new_dict(), bk = Obj::new_dict();
    c.set("core", Obj::str(name)); c.set("production", Obj::boolean(name == prod));
    double net = 0.0, cost = 0.0;
    for(const char *k : BOOKS) {
      Obj b = book_of(root + "/trading/coinbase/" + k);
      if(b.kind != Obj::DICT) continue;
      net += b.get("net")->num();
      bk.set(k, b);
    }
    for(auto &d : ai_costs(root)) cost += d.second;
    c.set("books", bk); c.set("net", Obj::number(py::round(net, 2))); c.set("ai_cost", Obj::number(py::round(cost, 2)));
    c.set("net_after_ai", Obj::number(py::round(net - cost, 2)));
    cores.push(c);
  }
  Obj out = Obj::new_dict();
  out.set("cores", cores);
  return out;
}

inline std::string books_summary(const Obj &b) {
  static const std::pair<const char *, const char *> label[] = {{"virtual", "cip"}, {"virtual_futures", "shorts"}, {"virtual_tam", "tam"}, {"virtual_fam", "fam"}};
  std::string parts;
  for(auto &c : b.get("cores")->list) {
    std::string one;
    for(auto &l : label) {
      const Obj *x = c.get("books")->get(l.first);
      if(x) one += std::string(one.empty() ? "" : ", ") + l.second + " " + py::f(x->get("net")->num(), 2);
    }
    if(c.get("ai_cost")->num() != 0) one += std::string(one.empty() ? "" : ", ") + "AI cost " + py::f(c.get("ai_cost")->num(), 2);
    parts += (parts.empty() ? "" : "; ") + c.get("core")->s + (c.get("production")->truthy() ? " (PROD)" : "") + " net " +
             py::f(c.get("net_after_ai")->num(), 2) + " (" + one + ")";
  }
  return "OCA books (marked to market, since start): " + parts;
}

inline std::string write_books(const std::string &main, const Obj &b) {
  std::string d = main + "/var/oca_scoreboard";
  std::filesystem::create_directories(d);
  std::string p = d + "/books.json";
  { std::ofstream f(p + ".tmp", std::ios::binary); f << b.dumps(1) << "\n"; }
  std::filesystem::rename(p + ".tmp", p);
  return p;
}

}  // namespace scoreboard
}  // namespace cores
}  // namespace oca

#endif  // __OCA_CORES_SCOREBOARD_H__
