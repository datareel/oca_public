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
// validate.h: the CIP validation backtest (oca_public python/oca_cip/validate.py's twin): a past day's day trade
// top 10 replayed on the day's own bars the way the Coinbase trader trades it (entry mode legs inside the peak
// window, exit mode targets, the break-even stop, the stop first within a bar, the flatten at 23:55 ET, the trader's
// fees), and each pick's 24 hour block levels replayed block by block. Writes the per-day CSV files and the learning
// databases (validation/learning.jsonl, learning_blocks.jsonl) the confidence model and the regression read.
// Pessimistic by design; an estimate of what the plan would have done, not financial advice. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CIP_VALIDATE_H__
#define __OCA_CIP_VALIDATE_H__

#include <dirent.h>
#include <zlib.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "frame.h"
#include "oca_clock.h"
#include "planner.h"
#include "py_fmt.h"
#include "pyobj.h"
#include "records.h"
#include "trade_settings.h"
#include "trader.h"

namespace oca {
namespace cip {
namespace validate {

namespace vfs = std::filesystem;
using py::Obj;
using oca::trader::opt;

static const double WIN = 0.002;
inline const std::vector<std::string> &FEATURE_COLUMNS() {
  static const std::vector<std::string> v{"Day_Trade_Score", "Collapse_Risk", "Warning_Count", "RVOL", "ATR_Pct", "Runup_P70",
                                          "Gain_To_Peak_Pct", "Reward_Risk", "Peak_State", "Weekend", "Entry_Style", "Spread_Pct",
                                          "Change_24h"};
  return v;
}
inline const std::vector<std::string> &RESULT_COLUMNS() {
  static const std::vector<std::string> v{
      "DT_Rank", "Trading_Day", "Product", "Day_Trade_Score", "Collapse_Risk", "Entry_Style", "Outcome", "Net_Pct", "Net_Dollars",
      "Fees", "Invested", "Entry_Mode", "Exit_Mode", "Average_Entry", "Exit_Reason", "Targets_Hit", "Max_Up_Pct", "Max_Down_Pct",
      "Reference_Price", "Buy_Start", "Add_Price", "Stop_Exit", "Sell_Target_1", "Sell_Target_4", "Entry_Window", "Day_Open",
      "Day_High", "Day_Low", "Day_Close", "Bars", "Why", "Predicted_Peak_Pct", "Hit_Target_1", "Stopped", "Entered"};
  return v;
}
inline const std::vector<std::string> &BLOCK_RESULT_COLUMNS() {
  static const std::vector<std::string> v{"DT_Rank", "Trading_Day", "Product", "Block", "Start", "End", "In_Peak", "Shift", "Buy",
                                          "Stop", "Sell_1", "Sell_2", "Outcome", "Net_Pct", "Net_Dollars", "Fees", "Invested",
                                          "Targets_Hit", "Exit_Reason", "Entered", "Stopped"};
  return v;
}

// _f: a finite float or nothing
inline opt F(const Obj *v) {
  opt x = oca::trader::num(v);
  if(!x || std::isnan(*x) || std::isinf(*x)) return std::nullopt;
  return x;
}
inline Obj O(const opt &v) { return v ? Obj::number(*v) : Obj::none(); }

struct Bar { int64_t t; double open, high, low, close; };   // t = start, UTC seconds
typedef std::vector<Bar> BarList;

// to_ohlcv: candles -> bars sorted by time, duplicates keep the last
inline BarList to_bars(const std::vector<py::Row> &candles) {
  std::map<int64_t, Bar> m;
  for(auto &r : candles) {
    int64_t t = records::parse_utc(r.s("start"));
    m[t] = Bar{t, r.f("open"), r.f("high"), r.f("low"), r.f("close")};
  }
  BarList out;
  for(auto &kv : m) out.push_back(kv.second);
  return out;
}

inline int64_t day_start_utc(int64_t days) {
  int y; unsigned mo, d;
  clock::civil_from_days(days, y, mo, d);
  return clock::et_to_utc(y, mo, d, 0, 0, 0);
}

// The bars of `day` (US Eastern) that start at or after `after` (floored to 5 minutes) and before the flatten
// (day start + 23:55 of elapsed time, as pandas adds a Timedelta)
inline BarList day_bars(const BarList &bars, int64_t days, const int64_t *after, int flatten_minute = 23 * 60 + 55) {
  int64_t start = day_start_utc(days), end = start + (int64_t)flatten_minute * 60;
  if(after) start = std::max(start, clock::floor_div(*after, 300) * 300);
  BarList out;
  for(auto &b : bars) if(b.t >= start && b.t < end) out.push_back(b);
  return out;
}

inline bool in_window(int64_t t, const Obj *start_how, const Obj *end_how) {
  opt s = F(start_how), e = F(end_how);
  if(!s || !e) return true;
  int how = clock::hour_of_week(t);
  int si = (int)*s, ei = (int)*e;
  return si < ei ? (si <= how && how < ei) : (how >= si || how < ei);
}

struct Plan {
  opt buy_start, add_price, stop;
  std::vector<double> legs, targets;
  bool has_legs = false;
  int be_after = 2;
};

struct Sim {
  bool entered = false, stopped = false;
  double invested = 0, net_dollars = 0, fees = 0;
  opt avg, net_pct, max_up, max_down, day_open, day_high, day_low, day_close;
  std::string exit_reason = "no bars";
  long long targets_hit = 0, bars = 0;
  // the sim dict in Python's key order
  std::vector<std::pair<std::string, Obj>> items() const {
    return {{"Entered", Obj::boolean(entered)}, {"Stopped", Obj::boolean(stopped)}, {"Invested", Obj::number(invested)},
            {"Average_Entry", O(avg)}, {"Net_Dollars", Obj::number(net_dollars)}, {"Fees", Obj::number(fees)}, {"Net_Pct", O(net_pct)},
            {"Exit_Reason", Obj::str(exit_reason)}, {"Targets_Hit", Obj::integer(targets_hit)}, {"Max_Up_Pct", O(max_up)},
            {"Max_Down_Pct", O(max_down)}, {"Day_Open", O(day_open)}, {"Day_High", O(day_high)}, {"Day_Low", O(day_low)},
            {"Day_Close", O(day_close)}, {"Bars", Obj::integer(bars)}};
  }
};

// simulate: a plan against bars (fees: maker %, taker %, slippage %; window: entries only inside it)
inline Sim simulate(const Plan &plan, const BarList &bars, double notional, const Obj *win_s, const Obj *win_e, bool window,
                    const double *fees) {
  Sim out;
  // a Sim with no bars keeps Invested 0.0 / Net_Dollars 0.0 / Fees 0.0 as floats and the rest None
  if(bars.empty() || !plan.buy_start || !plan.stop || plan.targets.empty()) return out;
  double maker = fees ? fees[0] / 100 : 0.0, taker = fees ? fees[1] / 100 : 0.0, slip = fees ? fees[2] / 100 : 0.0;
  double stop = *plan.stop;
  double hi = bars[0].high, lo = bars[0].low;
  for(auto &b : bars) { if(b.high > hi) hi = b.high; if(b.low < lo) lo = b.low; }
  out.day_open = bars[0].open; out.day_high = hi; out.day_low = lo; out.day_close = bars.back().close; out.bars = (long long)bars.size();
  std::vector<std::pair<opt, double>> legs;
  if(plan.has_legs && !plan.legs.empty()) for(double p : plan.legs) legs.push_back({p, notional / (double)plan.legs.size()});
  else if(plan.add_price) legs = {{plan.buy_start, notional / 2}, {plan.add_price, notional / 2}};
  else legs = {{plan.buy_start, notional}};
  double share = 1.0 / (double)plan.targets.size();
  double coins = 0, cost = 0, proceeds = 0, position = 0, fee = 0;
  long long hits = 0;
  bool stopped = false;
  std::string reason;
  bool have_reason = false;
  std::vector<double> remaining = plan.targets;
  for(auto &bar : bars) {
    double low = bar.low, high = bar.high, bopen = bar.open;
    if(!window || in_window(bar.t, win_s, win_e)) {
      for(auto &leg : legs) {
        if(leg.first && low <= *leg.first) {
          double fill = std::min(*leg.first, bopen);
          double qty = leg.second / fill;
          coins = coins + qty; cost = cost + leg.second; position = position + qty;
          fee += leg.second * maker;
          leg.first = std::nullopt;
        }
      }
    }
    if(position <= 0) continue;
    double avg = cost / coins;
    if(low <= stop) {
      double value = std::min(stop, bopen) * (1 - slip) * position;
      proceeds = proceeds + value; fee = fee + value * taker;
      position = 0.0; stopped = true;
      reason = "stopped at " + py::g(stop, 6); have_reason = true;
      break;
    }
    while(!remaining.empty() && high >= remaining[0]) {
      double target = remaining[0];
      remaining.erase(remaining.begin());
      double sell = std::min(position, coins * share);
      proceeds = proceeds + target * sell; fee = fee + target * sell * maker;
      position -= sell;
      hits += 1;
      if(plan.be_after && hits >= plan.be_after) stop = std::max(stop, avg * (1 + maker + taker));
    }
    if(position <= 1e-12 && coins) {
      position = 0.0;
      reason = "hit all " + std::to_string(hits) + " targets"; have_reason = true;
      break;
    }
  }
  if(position > 0) {
    double close = bars.back().close;
    double value = close * (1 - slip) * position;
    proceeds = proceeds + value; fee = fee + value * taker;
    reason = hits ? std::to_string(hits) + " target(s), rest flattened at " + py::g(close, 6) : "flattened at " + py::g(close, 6);
    have_reason = true;
  }
  opt avg = coins ? opt(cost / coins) : std::nullopt;
  double net = proceeds - cost - fee;
  out.entered = coins > 0; out.stopped = stopped; out.invested = py::round(cost, 2); out.fees = py::round(fee, 2);
  out.avg = avg; out.net_dollars = coins ? py::round(net, 2) : 0.0;
  out.net_pct = cost ? opt(py::round(net / cost, 4)) : std::nullopt;
  out.targets_hit = hits;
  out.exit_reason = have_reason && !reason.empty() ? reason : "never dipped to the start price in the entry window";
  out.max_up = avg && *avg ? opt(py::round(*out.day_high / *avg - 1, 4)) : std::nullopt;
  out.max_down = avg && *avg ? opt(py::round(*out.day_low / *avg - 1, 4)) : std::nullopt;
  return out;
}

struct Traded { Plan plan; std::string entry_mode, exit_mode; };

inline Traded trader_plan(const Obj &pick, const oca::trader::TradeSettings &s) {
  namespace T = oca::trader;
  Traded t;
  t.entry_mode = T::entry_mode(pick);
  t.exit_mode = T::exit_mode(pick, s.split_min_reward_risk, s.ladder_min_reward_risk);
  t.plan.buy_start = F(pick.get("Buy_Start")); t.plan.add_price = F(pick.get("Add_Price")); t.plan.stop = F(pick.get("Stop_Exit"));
  t.plan.legs = T::buy_levels(pick, t.entry_mode); t.plan.has_legs = true;
  // plan.get('Targets') or the Sell_Target_1..4 columns
  std::vector<double> tg = T::targets(pick, t.exit_mode);
  if(tg.empty()) for(int i = 1; i <= 4; i++) { opt x = F(pick.get("Sell_Target_" + std::to_string(i))); if(x) tg.push_back(*x); }
  t.plan.targets = tg;
  t.plan.be_after = t.exit_mode == T::SPLIT ? 1 : t.exit_mode == T::LADDER ? 2 : 0;
  return t;
}

// (outcome, why)
inline std::pair<std::string, std::string> classify(const Sim &sim, long long targets = 4) {
  if(!sim.entered) return {"No entry", "The price never dipped to the start position in the entry window, so no trade was taken"};
  long long hits = sim.targets_hit;
  if(sim.stopped) return {"Loss (stopped)", "Stopped out for " + py::pct(*sim.net_pct, 1, true) + " after " + std::to_string(hits) + " target(s)"};
  if(!sim.net_pct) return {"No result", sim.exit_reason};
  double net = *sim.net_pct;
  if(net > WIN) {
    std::string peak = hits >= targets ? "hit every target" : hits ? "hit " + std::to_string(hits) + " of " + std::to_string(targets) + " targets" : "closed in profit";
    return {"Win", peak + ", " + py::pct(net, 1, true) + " on the money invested"};
  }
  if(net < -WIN) return {"Loss", "flattened down " + py::pct(net, 1, true) + " (" + std::to_string(hits) + " target(s) hit)"};
  return {"Breakeven", "about flat (" + py::pct(net, 1, true) + ")"};
}

// ---- the archived lists ----
inline std::string read_maybe_gz(const std::string &path) {
  std::string out;
  if(path.size() > 3 && path.compare(path.size() - 3, 3, ".gz") == 0) {
    gzFile g = gzopen(path.c_str(), "rb");
    if(!g) return out;
    char buf[65536];
    int n;
    while((n = gzread(g, buf, sizeof(buf))) > 0) out.append(buf, (size_t)n);
    gzclose(g);
    return out;
  }
  std::ifstream in(path, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

inline std::vector<Obj> read_csv_any(const std::string &path) {   // pd.read_csv(path, float_precision='round_trip')
  std::string tmp_text = read_maybe_gz(path);
  if(path.size() > 3 && path.compare(path.size() - 3, 3, ".gz") == 0) {
    std::string tmp = vfs::temp_directory_path().string() + "/oca_validate_" + std::to_string(getpid()) + ".csv";
    { std::ofstream f(tmp, std::ios::binary); f << tmp_text; }
    std::vector<Obj> rows = oca::trader::read_csv_records(tmp);
    vfs::remove(tmp);
    return rows;
  }
  return oca::trader::read_csv_records(path);
}

struct Paths {
  std::string root;
  std::string cip() const { return root + "/screeners/cip"; }
  std::string reports() const { return cip() + "/reports"; }
  std::string archive() const { return reports() + "/archive"; }
  std::string validation() const { return cip() + "/validation"; }
};

inline std::vector<std::string> glob_prefix(const std::string &folder, const std::string &prefix) {
  std::vector<std::string> out;
  if(DIR *d = opendir(folder.c_str())) {
    while(dirent *e = readdir(d)) {
      std::string n = e->d_name;
      if(n.rfind(prefix, 0) != 0) continue;
      bool csv = n.size() >= 4 && n.compare(n.size() - 4, 4, ".csv") == 0, gz = n.size() >= 7 && n.compare(n.size() - 7, 7, ".csv.gz") == 0;
      if(csv || gz) out.push_back(folder + "/" + n);
    }
    closedir(d);
  }
  return out;
}

// The archived files of `kind` stamped on `day` or the day before (archive and archive/history), by name
inline std::vector<std::string> archived(const Paths &p, const std::string &kind, int64_t days) {
  std::vector<std::string> out;
  for(int64_t d : {days - 1, days}) {
    std::string ds = clock::day_string(d);
    std::string compact = ds.substr(0, 4) + ds.substr(5, 2) + ds.substr(8, 2);
    for(auto &folder : {p.archive(), p.archive() + "/history"}) {
      auto got = glob_prefix(folder, kind + "_" + compact + "_");
      out.insert(out.end(), got.begin(), got.end());
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const std::string &a, const std::string &b) {
    return a.substr(a.rfind('/') + 1) < b.substr(b.rfind('/') + 1);
  });
  return out;
}

// The run time in an archived file name: YYYYMMDDHHMMSS as a number (naive ET) or -1
inline long long run_stamp(const std::string &path) {
  static const std::regex re(R"(_(\d{8})_(\d{6})\.csv(\.gz)?$)");
  std::string name = path.substr(path.rfind('/') + 1);
  std::smatch m;
  if(!std::regex_search(name, m, re)) return -1;
  std::string s = m[1].str() + m[2].str();
  int mo = std::stoi(s.substr(4, 2)), d = std::stoi(s.substr(6, 2)), h = std::stoi(s.substr(8, 2)), mi = std::stoi(s.substr(10, 2)), se = std::stoi(s.substr(12, 2));
  if(mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || se > 59) return -1;
  return std::stoll(s);
}

inline int64_t stamp_utc(long long st) {   // naive ET YYYYMMDDHHMMSS -> UTC
  std::string s = std::to_string(st);
  return clock::et_to_utc(std::stoi(s.substr(0, 4)), (unsigned)std::stoi(s.substr(4, 2)), (unsigned)std::stoi(s.substr(6, 2)),
                          std::stoi(s.substr(8, 2)), std::stoi(s.substr(10, 2)), std::stoi(s.substr(12, 2)));
}

struct Found { bool ok = false; std::vector<Obj> picks; long long stamp = 0; std::vector<Obj> levels; };

inline std::string str_of(const Obj *v) { return v ? v->pystr() : "None"; }

// The newest list made for `day` at or before the cutoff that day, else the earliest one made for it, with its run's
// 24 hour block levels
inline Found find_list_for_day(const Paths &p, int64_t days, const std::string &cutoff = "00:30") {
  Found f;
  std::string ds = clock::day_string(days);
  int cm = clock::parse_hhmm(cutoff);
  long long limit = std::stoll(ds.substr(0, 4) + ds.substr(5, 2) + ds.substr(8, 2)) * 1000000LL + (cm / 60) * 10000 + (cm % 60) * 100;
  struct C { long long st; std::string path; std::vector<Obj> rows; };
  std::vector<C> found;
  for(auto &path : archived(p, "cip_daytrade_top10", days)) {
    long long st = run_stamp(path);
    if(st < 0) continue;
    std::vector<Obj> df;
    try { df = read_csv_any(path); } catch(...) { continue; }
    if(df.empty() || !df[0].has("Trading_Day")) continue;
    std::vector<Obj> keep;
    for(auto &r : df) if(str_of(r.get("Trading_Day")) == ds) keep.push_back(r);
    if(!keep.empty()) found.push_back({st, path, keep});
  }
  if(found.empty()) return f;
  const C *best = nullptr;
  for(auto &c : found) if(c.st <= limit && (!best || c.st > best->st)) best = &c;      // max: the first of equal stamps
  if(!best) for(auto &c : found) if(!best || c.st < best->st) best = &c;
  f.ok = true; f.picks = best->rows; f.stamp = best->st;
  std::string dir = best->path.substr(0, best->path.rfind('/')), name = best->path.substr(best->path.rfind('/') + 1);
  std::string blocks = std::regex_replace(name, std::regex("cip_daytrade_top10_"), "cip_daytrade_levels_24h_");
  std::vector<std::string> names = {blocks, blocks.size() > 3 && blocks.compare(blocks.size() - 3, 3, ".gz") == 0 ? blocks.substr(0, blocks.size() - 3) : blocks + ".gz"};
  std::vector<std::string> cands;
  for(auto &n : names) cands.push_back(dir + "/" + n);
  for(auto &d : {p.archive(), p.archive() + "/history"}) for(auto &n : names) cands.push_back(d + "/" + n);
  for(auto &c : cands) {
    if(vfs::exists(c)) {
      try { f.levels = read_csv_any(c); } catch(...) {}
      break;
    }
  }
  return f;
}

inline void atomic_write_text(const std::string &path, const std::string &text) {
  vfs::create_directories(vfs::path(path).parent_path());
  std::string tmp = path + ".tmp" + std::to_string(getpid());
  { std::ofstream f(tmp, std::ios::binary); f << text; }
  vfs::rename(tmp, path);
}

// Writes `records` for `day` to a learning database, replacing any earlier records of that day
inline void replace_learning(const std::string &path, const std::string &day, const std::vector<Obj> &records) {
  std::string keep;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) {
    if(!line.empty() && line.back() == '\r') line.pop_back();
    Obj r;
    try { r = py::loads(line); } catch(...) { continue; }
    if(r.kind == Obj::NONE && line.find_first_not_of(" \t") == std::string::npos) continue;
    const Obj *td = r.kind == Obj::DICT ? r.get("trading_day") : nullptr;
    if(!(td && td->kind == Obj::STR && td->s == day)) keep += line + "\n";
  }
  for(auto &r : records) keep += r.dumps() + "\n";
  atomic_write_text(path, keep);
}

// candles(product, granularity, hours): CANDLE rows ending now (throws when every source failed)
typedef std::function<std::vector<py::Row>(const std::string &, const std::string &, int)> CandleFn;

struct Result {
  std::string day;
  bool have_list = false;
  long long list_time = 0;
  std::vector<Obj> rows, blocks;
  std::vector<std::string> missing;
};

inline py::Value value_of(const Obj &o) {
  switch(o.kind) {
    case Obj::BOOL: return py::Value::boolean(o.b);
    case Obj::INT: return py::Value::integer(o.i);
    case Obj::FLOAT: return py::Value::number(o.f);
    case Obj::STR: return py::Value::str(o.s);
    default: return py::Value::null();
  }
}
inline std::vector<py::Row> to_rows(const std::vector<Obj> &objs) {
  std::vector<py::Row> out;
  for(auto &o : objs) {
    py::Row r;
    for(auto &kv : o.dict) r[kv.first] = value_of(kv.second);
    out.push_back(r);
  }
  return out;
}

inline Obj dict(const std::vector<std::pair<std::string, Obj>> &kv) {
  Obj o = Obj::new_dict();
  for(auto &x : kv) o.set(x.first, x.second);
  return o;
}

inline Obj get_or_none(const Obj &r, const std::string &k) { const Obj *v = r.get(k); return v ? *v : Obj::none(); }

// One pick's levels for one block of the day, replayed on that block's bars after the list was made
inline bool validate_block(const Obj &pick, const Obj &blk, const BarList &bars, int64_t list_utc, double notional, const double *fees, Obj &out) {
  opt so = F(blk.get("Start")), eo = F(blk.get("End"));
  long long a = so ? (long long)*so : 0, b = eo ? (long long)*eo : 0;
  BarList part;
  for(auto &x : bars) { int h = clock::to_et(x.t).hour; if(h >= a && h < b) part.push_back(x); }
  if(part.empty() || !F(blk.get("Buy"))) return false;
  opt ref = F(pick.get("Reference_Price"));
  bool started = part[0].t > list_utc + 300;
  double shift = started && ref && *ref ? part[0].open / *ref : 1.0;
  const char *keys[4] = {"Buy", "Stop", "Sell_1", "Sell_2"};
  double lv[4];
  for(int i = 0; i < 4; i++) { opt v = F(blk.get(keys[i])); lv[i] = (v ? *v : NAN) * shift; }
  Plan pl;
  pl.buy_start = lv[0]; pl.stop = lv[1]; pl.targets = {lv[2], lv[3]};
  // Python: _f drops a missing target from the list
  pl.targets.erase(std::remove_if(pl.targets.begin(), pl.targets.end(), [](double x) { return std::isnan(x); }), pl.targets.end());
  if(std::isnan(lv[1])) pl.stop = std::nullopt;
  Sim sim = simulate(pl, part, notional, nullptr, nullptr, false, fees);
  std::string outcome = classify(sim, 2).first;
  const Obj *ip = blk.get("In_Peak");
  bool in_peak = ip && ((ip->kind == Obj::BOOL && ip->b) || (ip->kind == Obj::STR && ip->s == "True") || (ip->kind == Obj::INT && ip->i == 1) ||
                        (ip->kind == Obj::FLOAT && ip->f == 1.0));
  std::vector<std::pair<std::string, Obj>> kv = {
      {"DT_Rank", get_or_none(pick, "DT_Rank")}, {"Trading_Day", get_or_none(pick, "Trading_Day")}, {"Product", get_or_none(pick, "Product")},
      {"Block", get_or_none(blk, "Block")}, {"Start", Obj::integer(a)}, {"End", Obj::integer(b)}, {"In_Peak", Obj::boolean(in_peak)},
      {"Shift", Obj::number(py::round(shift, 4))}};
  for(int i = 0; i < 4; i++) kv.push_back({keys[i], Obj::number(py::round(lv[i], 10))});
  kv.push_back({"Outcome", Obj::str(outcome)});
  auto it = sim.items();
  for(const char *k : {"Net_Pct", "Net_Dollars", "Fees", "Invested", "Targets_Hit", "Exit_Reason", "Entered", "Stopped"})
    for(auto &x : it) if(x.first == k) kv.push_back(x);
  out = dict(kv);
  return true;
}

inline bool truthy_obj(const Obj *v) { return v && v->truthy() && !(v->kind == Obj::FLOAT && std::isnan(v->f)); }

// Validates the day trade list (and its 24 hour block levels) for one trading day
inline Result validate_day(const Paths &paths, CandleFn candles, int64_t days, int64_t now, double notional = 1000.0,
                           const std::string &cutoff = "00:30", int flatten_minute = 23 * 60 + 55) {
  Result res;
  res.day = clock::day_string(days);
  Found found = find_list_for_day(paths, days, cutoff);
  if(!found.ok) return res;
  res.have_list = true;
  res.list_time = found.stamp;
  int64_t list_utc = stamp_utc(found.stamp);
  oca::trader::TradeSettings settings;
  try { settings = oca::trader::TradeSettings::load(paths.root + "/trading/trade_settings.json"); } catch(const std::exception &) { settings = oca::trader::TradeSettings(); }
  double fees[3] = {settings.maker_fee_pct, settings.taker_fee_pct, settings.slippage_pct};
  int64_t start = day_start_utc(days);
  std::vector<Obj> records, block_records;
  for(auto &pick : found.picks) {
    std::string product = str_of(pick.get("Product"));
    BarList raw;
    try {
      int hours = std::max<int64_t>(1, clock::floor_div(now - start, 3600) + 1);
      auto day_only = [&](const BarList &b) { BarList o; for(auto &x : b) if(clock::to_et(x.t).days == days) o.push_back(x); return o; };
      raw = day_only(to_bars(candles(product, "FIVE_MINUTE", hours)));
      if(raw.size() < 100) raw = day_only(to_bars(candles(product, "ONE_HOUR", hours)));
    } catch(const std::exception &) {
      res.missing.push_back(product);
      continue;
    }
    BarList bars = day_bars(raw, days, &list_utc, flatten_minute);
    if(bars.empty()) { res.missing.push_back(product); continue; }
    opt sf = F(pick.get("Size_Factor"));
    double size = notional * (sf && *sf ? *sf : 1.0);
    Traded traded = trader_plan(pick, settings);
    Sim sim = simulate(traded.plan, bars, size, pick.get("Peak_Start_How"), pick.get("Peak_End_How"), true, fees);
    auto cw = classify(sim, traded.plan.targets.empty() ? 4 : (long long)traded.plan.targets.size());
    const Obj *ew = pick.get("Entry_Window");
    std::vector<std::pair<std::string, Obj>> kv = {
        {"DT_Rank", get_or_none(pick, "DT_Rank")}, {"Trading_Day", Obj::str(res.day)}, {"Product", Obj::str(product)},
        {"Day_Trade_Score", O(F(pick.get("Day_Trade_Score")))}, {"Collapse_Risk", get_or_none(pick, "Collapse_Risk")},
        {"Entry_Style", get_or_none(pick, "Entry_Style")}, {"Outcome", Obj::str(cw.first)}, {"Why", Obj::str(cw.second)},
        {"Predicted_Peak_Pct", O(F(pick.get("Gain_To_Peak_Pct")))}, {"Hit_Target_1", Obj::boolean(sim.targets_hit >= 1)},
        {"Entry_Window", ew && ew->kind == Obj::STR ? *ew : Obj::str("")}, {"Entry_Mode", Obj::str(traded.entry_mode)},
        {"Exit_Mode", Obj::str(traded.exit_mode)}};
    for(const char *k : {"Reference_Price", "Buy_Start", "Add_Price", "Stop_Exit", "Sell_Target_1", "Sell_Target_4"}) kv.push_back({k, O(F(pick.get(k)))});
    for(auto &x : sim.items()) kv.push_back(x);
    res.rows.push_back(dict(kv));
    Obj feature = Obj::new_dict();
    for(auto &k : FEATURE_COLUMNS()) feature.set(k, get_or_none(pick, k));
    const Obj *w = pick.get("Warnings");
    long long wc = 0;
    if(w && w->kind == Obj::STR && !w->s.empty()) {
      wc = 1;
      for(size_t pos = w->s.find("; "); pos != std::string::npos; pos = w->s.find("; ", pos + 2)) wc++;
    }
    feature.set("Warning_Count", Obj::integer(wc));
    records.push_back(dict({{"trading_day", Obj::str(res.day)}, {"product", Obj::str(product)}, {"rank", get_or_none(pick, "DT_Rank")},
                            {"features", feature}, {"outcome", Obj::str(cw.first)}, {"net_pct", O(sim.net_pct)},
                            {"net_dollars", Obj::number(sim.net_dollars)}, {"fees", Obj::number(sim.fees)}, {"targets_hit", Obj::integer(sim.targets_hit)},
                            {"entry_mode", Obj::str(traded.entry_mode)}, {"exit_mode", Obj::str(traded.exit_mode)},
                            {"stopped", Obj::boolean(sim.stopped)}, {"entered", Obj::boolean(sim.entered)}, {"why", Obj::str(cw.second)},
                            {"predicted_score", O(F(pick.get("Day_Trade_Score")))}, {"notional", Obj::number(size)}}));
    for(auto &blk : found.levels) {
      if(str_of(blk.get("Product")) != product) continue;
      Obj b;
      if(!validate_block(pick, blk, bars, list_utc, size, fees, b)) continue;
      res.blocks.push_back(b);
      const Obj *we = feature.get("Weekend");
      bool weekend = we && ((we->kind == Obj::BOOL && we->b) || (we->kind == Obj::STR && we->s == "True"));
      block_records.push_back(dict({{"trading_day", Obj::str(res.day)}, {"product", Obj::str(product)}, {"block", *b.get("Block")},
                                    {"in_peak", *b.get("In_Peak")}, {"outcome", *b.get("Outcome")}, {"net_pct", *b.get("Net_Pct")},
                                    {"net_dollars", *b.get("Net_Dollars")}, {"entered", *b.get("Entered")}, {"stopped", *b.get("Stopped")},
                                    {"weekend", Obj::boolean(weekend)}}));
    }
  }
  if(!records.empty()) replace_learning(paths.validation() + "/learning.jsonl", res.day, records);
  if(!block_records.empty()) replace_learning(paths.validation() + "/learning_blocks.jsonl", res.day, block_records);
  return res;
}

// The per-day CSV files (pipeline.run_validation's data files; the pages come with the page port)
inline void write_files(const Paths &paths, const Result &res) {
  atomic_write_text(paths.validation() + "/cip_validation_" + res.day + ".csv", to_csv(to_rows(res.rows), RESULT_COLUMNS()));
  atomic_write_text(paths.validation() + "/cip_validation_blocks_" + res.day + ".csv", to_csv(to_rows(res.blocks), BLOCK_RESULT_COLUMNS()));
}

}  // namespace validate
}  // namespace cip
}  // namespace oca

#endif  // __OCA_CIP_VALIDATE_H__
