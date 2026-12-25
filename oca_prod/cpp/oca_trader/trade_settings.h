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
// trade_settings.h: the trader's settings, paths and the production mode gate (oca_public
// python/oca_trader/settings.py's twin: the same keys and defaults in trading/trade_settings.json).
//
// Modes (production): off, virtual, paper, live. paper and live are refused for any core but the production core
// (the core registry's gate, personal 11/18); live_preview and live also need the live switch (live_switch.json:
// preview / live, set with a typed confirm), live also OCA_COINBASE_LIVE=1 and a production core with no AI agent. The old key paper_cash is read as virtual_cash.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADE_SETTINGS_H__
#define __OCA_TRADE_SETTINGS_H__

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "py_fmt.h"
#include "pyobj.h"

namespace oca {
namespace trader {

namespace fs = std::filesystem;

const char *const TRADING_DISABLED_ENV = "OCA_TRADING_DISABLED";
const char *const LIVE_ENV = "OCA_COINBASE_LIVE";
// The live switch (12/10/2026 safeguards): $OCA_DATA/trading/live_switch.json, OFF when the file is missing.
//   off      nothing is sent to Coinbase with the trade key, not even a read
//   preview  the read-only live check / status, live_preview (Coinbase's order preview) and preview-order
//   live     real orders (mode live, test-order) as well
// Turning it up needs the typed confirm (oca_trader live-switch preview|live --confirm "..."); turning it off never
// does (oca_trader live-switch off, oca_trader halt, automate/kill_all_oca.sh). Live also needs OCA_COINBASE_LIVE=1,
// and the production core (an AI core may trade live once it is the production core: personal 12/10/2026).
const char *const LIVE_CONFIRM = "LIVE coinbase";
const char *const PREVIEW_CONFIRM = "PREVIEW coinbase";

struct TradeConfigError : std::runtime_error {
  explicit TradeConfigError(const std::string &m) : std::runtime_error(m) {}
};

// Hard ceilings of the real money settings (review 11/21 S5): trade_settings.json and the settings window can lower the
// live_* limits but never set one above these; raising a ceiling is a code change.
struct LiveCeiling { const char *key; double max; };
inline const std::vector<LiveCeiling> &live_ceilings() {
  static const std::vector<LiveCeiling> c = {
      {"live_max_order_dollars", 1000.0},  {"live_max_position_dollars", 2500.0}, {"live_max_total_exposure", 10000.0},
      {"live_max_risk_per_trade", 250.0},  {"live_max_daily_loss", 1000.0},       {"live_max_open_positions", 10.0},
      {"live_max_orders_per_day", 200.0},  {"live_goal_amount", 1000.0},          {"live_goal_base_capital", 10000.0},
      {"live_max_orders_per_minute", 30.0}};
  return c;
}

struct TradeSettings {
  double max_position_dollars = 3300.0, max_risk_per_trade = 200.0, max_total_exposure = 10000.0;
  long long max_open_positions = 3, max_orders_per_day = 60;
  double max_daily_loss = 500.0, min_day_trade_score = 45.0;
  long long max_volume_rank = 100;
  double max_spread_pct = 0.5, min_depth_usd = 50000.0, max_limit_drift_pct = 3.0;
  bool require_peak_window = true;
  long long peak_window_pad_hours = 0;
  std::string entry_start = "00:00", entry_end = "22:00", manage_end = "23:50", flatten_at = "23:55";
  bool weekend_trading = true, use_plan_size_factor = true;
  double split_min_reward_risk = 1.5, ladder_min_reward_risk = 2.0;
  std::string downtrend_gate = "record";   // entry_gates.h: record (log only) / block (refuse; the owner's OK) / off
  std::string regime_gate = "record";      // entry_gates.h: no new longs in a bear regime: record / block (the owner's OK) / off
  long long max_losses_per_day = 0;        // session limit (QSG / Aziz): no new entries after N losing trades today; 0 = off
  std::string news_gate = "record";        // entry_gates.h breaking_news: record / block (the owner's OK) / off
  std::string similar_gate = "record";     // similar.h: how similar past setups ended: record / block (the owner's OK) / off
  double max_target1_pct = 0.0;            // trader.h place_exits: no exit target over the average cost + this percent; 0 = off
  double min_target_net_pct = 0.0;         // planner.h eligible: Target 1 must clear the round-trip fees (maker + taker) by
                                           // this many percent over Buy_Start; 0 = off (11/30 scoreboard: 11 of 13 PROD
                                           // trades never reached a Target 1 that sat under the ~1% fee round trip)
  long long similar_min_n = 8;             // similar.h: block only with at least this many similar setups (and a loss)
  std::vector<std::string> symbol_denylist;
  long long max_api_errors = 5;
  std::string live_quote = "USDC";
  double virtual_cash = 10000.0, maker_fee_pct = 0.40, taker_fee_pct = 0.60, slippage_pct = 0.05, min_order_dollars = 10.0;
  double virtual_min_bar_volume_usd = 1000.0, virtual_max_spread_pct = 1.0, virtual_spread_pct = 0.05,
         virtual_fast_range_atr = 4.0, virtual_through_pct = 0.05, virtual_touch_fill_prob = 0.3,
         virtual_participation_pct = 10.0, virtual_weekend_liquidity_factor = 0.6;
  long long virtual_gap_minutes = 15;
  double virtual_max_order_pct_adv = 1.0, virtual_max_through_pct = 5.0, virtual_api_fail_pct = 0.0;
  bool goal_enabled = true;
  std::string goal_period = "weekly";
  double goal_amount = 1000.0, goal_base_capital = 10000.0;
  std::string goal_start;
  long long goal_trades_per_day = 3;
  double goal_win_rate = 0.5, goal_reward_risk = 1.5, goal_min_risk = 10.0, goal_max_risk_pct = 2.0, goal_max_day_multiple = 2.0,
         goal_max_carryover_pct = 50.0;
  bool goal_stop_on_day_target = true;
  double goal_min_capital_pct = 50.0;
  double live_max_position_dollars = 1700.0, live_max_risk_per_trade = 75.0, live_max_total_exposure = 5000.0;
  long long live_max_open_positions = 3, live_max_orders_per_day = 60;
  double live_max_daily_loss = 250.0, live_min_day_trade_score = 45.0;
  // futures shorts (futures.h): Coinbase US futures; the virtual futures broker
  double short_min_score = 50.0;
  long long short_max_positions = 2;
  double short_risk_per_trade = 100.0, short_max_margin = 3000.0, short_max_daily_loss = 300.0, futures_fee_pct = 0.05,
         virtual_futures_cash = 10000.0;
  long long short_cooldown_days = 0;       // shorts.h: no new short on a coin stopped out in the last N OCA days; 0 = off
  // profit fixes (owner 12/08: "lets get all fixes build, testing and installed today")
  bool single_entry = false;               // trader.h enter: one buy per trade (a scale_in ladder becomes one full-size buy; no averaging down)
  double min_net_reward_risk = 0.0;        // trader.h enter: Target 1's net gain (after the fee round trip, under max_target1_pct)
                                           // must be at least this many times the stop's net loss; 0 = off
  bool stop_on_close = false;              // virtual_broker.h: a bracket stop acts on a 5 minute close under it, not the first touch
  double stop_backstop_pct = 3.0;          // ... with a hard stop this many percent under the stop price (a real collapse); 0 = none
  bool ai_no_rules = false;                // trader.h: an AI policy core's own plan rows skip every preset filter and gate (owner 12/08)
  long long ai_order_keep_min = 0;         // trader.h: an AI policy core keeps a working buy its newest plan left out this many minutes
  bool ai_shorts = false;                  // 12/09: an AI policy core's trade plan may name shorts on the perpetual coins, opened by
                                           // its short book (oca_winter cycle, virtual perps); the owner's switch (never self-tuned)
  // early signals (12/08 study, early_signals.h): off (default) / record / block
  std::string chase_gate = "off";          // no long after chase_max_change_24h in 24h, or a chase_volume_x hour without buyers
  double chase_max_change_24h = 0.10, chase_volume_x = 3.0;
  std::string flow_gate = "off";           // a long needs prints >= flow_min_buy_share buys and 2% bid/ask depth >= flow_min_book_ratio
  double flow_min_buy_share = 0.60, flow_min_book_ratio = 2.47;
  long long flow_window_min = 60;
  std::string btc_gate = "off";            // no long after BTC fell btc_drop_4h_pct over 4 hourly bars, or in no_long_start..no_long_end ET
  double btc_drop_4h_pct = 3.0;
  std::string no_long_start = "", no_long_end = "";
  std::string unlock_gate = "off";         // no long from unlock_days_before days ahead of an etc/oca_unlocks.json unlock
  long long unlock_days_before = 7;
  // fast moves and outages (the 12/23 simulator night): act (default) / record / off
  std::string btc_crash_cancel = "act";    // BTC btc_crash_pct under its high of the last btc_crash_min minutes: cancel the working buys, no new ones
  double btc_crash_pct = 2.0;
  long long btc_crash_min = 60;
  std::string news_exit = "act";           // sell a held coin at the market on a bearish weight 3 hack / delisting / insolvency headline
  long long bars_net_budget_sec = 30;      // a cycle's seconds of bar downloads, then market_follow's cache (also after a failed download); 0 = no cap
  bool short_reanchor_exit = false;         // shorts.h: an entry filled away from its trigger moves the exit's stop and target
                                            // by the same amount (11/20 SUP filled under its own target, "target" at a loss)
  // TAM / FAM hold trading (hold_trader.h): each model's plans followed on its own virtual account
  double hold_virtual_cash = 25000.0, hold_plan_dollars = 2500.0;
  // the float settings the JSON file gave as ints: Python keeps them ints, which shows where they are written
  // (the account's cash, str() in a refusal, a ledger record)
  std::set<std::string> ints;
  bool is_int(const std::string &k) const { return ints.count(k) > 0; }
  Obj val(const std::string &k, double v) const { return is_int(k) ? Obj::integer((long long)v) : Obj::number(v); }
  std::string str(const std::string &k, double v) const { return is_int(k) ? std::to_string((long long)v) : py::repr(v); }
  std::string live_goal_period = "daily";
  double live_goal_amount = 100.0, live_goal_base_capital = 5000.0;
  double live_max_order_dollars = 300.0;      // live broker only: a BUY over size x limit refused (hard cap per order)
  long long live_max_orders_per_minute = 10;  // live broker only: orders sent to Coinbase (closes too) in any 60 s; the
                                              // next one is refused, so a runaway loop stops (order_throttle.h)

  double live_value(const std::string &k) const {
    if(k == "live_max_order_dollars") return live_max_order_dollars;
    if(k == "live_max_orders_per_minute") return (double)live_max_orders_per_minute;
    if(k == "live_max_position_dollars") return live_max_position_dollars;
    if(k == "live_max_total_exposure") return live_max_total_exposure;
    if(k == "live_max_risk_per_trade") return live_max_risk_per_trade;
    if(k == "live_max_daily_loss") return live_max_daily_loss;
    if(k == "live_max_open_positions") return (double)live_max_open_positions;
    if(k == "live_max_orders_per_day") return (double)live_max_orders_per_day;
    if(k == "live_goal_amount") return live_goal_amount;
    if(k == "live_goal_base_capital") return live_goal_base_capital;
    return 0.0;
  }
  // the limits a file may hold (review 11/21 S5): no negative limit, no live_* limit over its ceiling
  void check_limits(const std::string &path) const {
    const std::pair<const char *, double> nonneg[] = {
        {"max_position_dollars", max_position_dollars}, {"max_risk_per_trade", max_risk_per_trade}, {"max_total_exposure", max_total_exposure},
        {"max_open_positions", (double)max_open_positions}, {"max_orders_per_day", (double)max_orders_per_day}, {"max_daily_loss", max_daily_loss},
        {"max_api_errors", (double)max_api_errors}, {"min_order_dollars", min_order_dollars}};
    for(auto &n : nonneg)
      if(!std::isfinite(n.second) || n.second < 0) throw TradeConfigError(path + ": " + n.first + " must be 0 or more");
    for(auto &c : live_ceilings()) {
      double v = live_value(c.key);
      if(!std::isfinite(v) || v < 0) throw TradeConfigError(path + ": " + c.key + " must be 0 or more");
      if(v > c.max) throw TradeConfigError(path + ": " + c.key + " " + py::g(v, 10) + " is over its ceiling " + py::g(c.max, 10) +
                                           " (trade_settings.h live_ceilings; raising it is a code change)");
    }
  }
  // the per-order cap the live broker applies: never more than one position may cost
  double live_order_cap() const { return std::min(live_max_order_dollars, live_max_position_dollars); }

  // live: every risk setting back to its default, then the live_* limits
  TradeSettings live_settings() const {
    TradeSettings base, out = *this;
    out.max_volume_rank = base.max_volume_rank; out.max_spread_pct = base.max_spread_pct; out.min_depth_usd = base.min_depth_usd;
    out.max_limit_drift_pct = base.max_limit_drift_pct; out.require_peak_window = base.require_peak_window;
    out.peak_window_pad_hours = base.peak_window_pad_hours; out.entry_start = base.entry_start; out.entry_end = base.entry_end;
    out.weekend_trading = base.weekend_trading; out.use_plan_size_factor = base.use_plan_size_factor;
    out.split_min_reward_risk = base.split_min_reward_risk; out.ladder_min_reward_risk = base.ladder_min_reward_risk;
    out.goal_enabled = base.goal_enabled; out.goal_start = base.goal_start; out.goal_trades_per_day = base.goal_trades_per_day;
    out.goal_win_rate = base.goal_win_rate; out.goal_reward_risk = base.goal_reward_risk; out.goal_min_risk = base.goal_min_risk;
    out.goal_max_risk_pct = base.goal_max_risk_pct; out.goal_max_day_multiple = base.goal_max_day_multiple;
    out.goal_max_carryover_pct = base.goal_max_carryover_pct; out.goal_stop_on_day_target = base.goal_stop_on_day_target;
    out.goal_min_capital_pct = base.goal_min_capital_pct; out.downtrend_gate = base.downtrend_gate;
    out.regime_gate = base.regime_gate; out.max_losses_per_day = base.max_losses_per_day;
    out.similar_gate = base.similar_gate; out.similar_min_n = base.similar_min_n; out.news_gate = base.news_gate;
    out.overlay = "";             // live never takes a regime overlay (it holds only risk keys, reset above)
    out.peak_overlays = nlohmann::json::object(); out.peak_layer = "";   // nor a peak layer
    out.max_position_dollars = live_max_position_dollars; out.max_risk_per_trade = live_max_risk_per_trade;
    out.max_total_exposure = live_max_total_exposure; out.max_open_positions = live_max_open_positions;
    out.max_orders_per_day = live_max_orders_per_day; out.max_daily_loss = live_max_daily_loss;
    out.min_day_trade_score = live_min_day_trade_score; out.goal_period = live_goal_period; out.goal_amount = live_goal_amount;
    out.goal_base_capital = live_goal_base_capital;
    return out;
  }
  TradeSettings for_mode(const std::string &mode) const { return mode == "live" || mode == "live_preview" ? live_settings() : *this; }

  static std::string product(const std::string &t) {
    std::string s = t;
    while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
    while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
    for(auto &c : s) c = (char)toupper((unsigned char)c);
    return s.find('-') == std::string::npos ? s + "-USD" : s;
  }

  // Defaults, overridden by the JSON file when it is there; unknown or secret-like keys are refused
  // the keys a regime overlay may set: the risk keys live mode never takes from the files (live_settings) and the
  // virtual futures short book's keys; live runs never read an overlay (regime v2 overlays, 11/24; settings.py
  // OVERLAY_KEYS)
  static const std::set<std::string> &risk_keys() {
    static const std::set<std::string> k = {"max_position_dollars", "max_risk_per_trade", "max_total_exposure", "max_open_positions",
      "max_orders_per_day", "max_daily_loss", "min_day_trade_score", "max_volume_rank", "max_spread_pct", "min_depth_usd",
      "max_limit_drift_pct", "require_peak_window", "peak_window_pad_hours", "entry_start", "entry_end", "weekend_trading",
      "use_plan_size_factor", "split_min_reward_risk", "ladder_min_reward_risk", "goal_enabled", "goal_period", "goal_amount",
      "goal_base_capital", "goal_start", "goal_trades_per_day", "goal_win_rate", "goal_reward_risk", "goal_min_risk",
      "goal_max_risk_pct", "goal_max_day_multiple", "goal_max_carryover_pct", "goal_stop_on_day_target", "goal_min_capital_pct",
      "downtrend_gate", "regime_gate", "max_losses_per_day", "similar_gate", "similar_min_n", "news_gate", "short_min_score", "short_max_positions", "short_risk_per_trade", "short_max_daily_loss"};
    return k;
  }
  // overlay_path(path, state): trade_settings_<state>.json next to the settings file ("" without a state)
  static std::string overlay_path(const std::string &path, const std::string &state) {
    if(path.empty() || state.empty()) return "";
    return (fs::path(path).parent_path() / ("trade_settings_" + state + ".json")).string();
  }
  std::string overlay;          // the regime overlay file laid over the settings ("" = none); not a setting
  // peak_overlays (OSA's session overlays, 11/25; claude_code_docs OCA_PEAK_HOUR_OVERLAYS_HANDOFF_20261125.md):
  // {"peak": {...}, "shoulder": {...}, "off_peak": {...}, "weekend": {...}}, each layer only risk_keys(); empty = off.
  // The trader lays the layer of the hour over the settings at the start of each pass (with_peak_layer), after the
  // regime overlay; live never takes one
  nlohmann::json peak_overlays = nlohmann::json::object();
  std::string peak_layer;       // the peak layer laid over these settings ("" = none); not a setting
  nlohmann::json raw = nlohmann::json::object();   // the merged file + regime overlay keys (with_peak_layer re-reads them)
  std::string source;           // the settings file's path, for the messages
  static const std::vector<std::string> &peak_layer_names() { static const std::vector<std::string> v{"peak", "shoulder", "off_peak", "weekend"}; return v; }
  static void check_peak_overlays(const nlohmann::json &po, const std::string &path) {
    if(!po.is_object()) throw TradeConfigError(path + ": peak_overlays must be an object of layers (peak, shoulder, off_peak, weekend)");
    for(auto it = po.begin(); it != po.end(); ++it) {
      const auto &names = peak_layer_names();
      if(std::find(names.begin(), names.end(), it.key()) == names.end())
        throw TradeConfigError(path + ": unknown peak_overlays layer '" + it.key() + "' (peak, shoulder, off_peak, weekend)");
      if(!it.value().is_object()) throw TradeConfigError(path + ": peak_overlays." + it.key() + " must be an object of settings");
      std::vector<std::string> bad;
      for(auto k = it.value().begin(); k != it.value().end(); ++k) if(!risk_keys().count(k.key())) bad.push_back(k.key());
      std::sort(bad.begin(), bad.end());
      if(!bad.empty()) {
        std::string m;
        for(auto &b : bad) m += (m.empty() ? "" : ", ") + b;
        throw TradeConfigError(path + ": peak_overlays." + it.key() + " may hold only risk and short settings, not: " + m);
      }
    }
  }
  // these settings with peak_overlays[layer] laid over them (itself when the layer is not set); throws on a bad value
  TradeSettings with_peak_layer(const std::string &layer) const {
    if(layer.empty() || !peak_overlays.contains(layer)) { TradeSettings out = *this; out.peak_layer = ""; return out; }
    nlohmann::json j = raw;
    for(auto it = peak_overlays[layer].begin(); it != peak_overlays[layer].end(); ++it) j[it.key()] = it.value();
    TradeSettings out = parse(j, source + " (peak_overlays." + layer + ")");
    out.overlay = overlay; out.raw = raw; out.source = source; out.peak_layer = layer;
    return out;
  }

  // load(path, state): the settings file, then (with a regime state) trade_settings_<state>.json's keys over it when
  // that file exists; an overlay may hold only risk_keys()
  static TradeSettings load(const std::string &path, const std::string &state = "") {
    TradeSettings s;
    std::string op = overlay_path(path, state);
    bool have_overlay = !op.empty() && fs::exists(op);
    if((path.empty() || !fs::exists(path)) && !have_overlay) return s;
    nlohmann::json j = nlohmann::json::object();
    if(!path.empty() && fs::exists(path)) {
      try {
        std::ifstream in(path);
        j = nlohmann::json::parse(in);
      } catch(const std::exception &e) { throw TradeConfigError("cannot read " + path + ": " + e.what()); }
      if(!j.is_object()) throw TradeConfigError(path + " must hold a JSON object");
    }
    if(have_overlay) {
      nlohmann::json o;
      try {
        std::ifstream in(op);
        o = nlohmann::json::parse(in);
      } catch(const std::exception &e) { throw TradeConfigError("cannot read " + op + ": " + e.what()); }
      if(!o.is_object()) throw TradeConfigError(op + " must hold a JSON object");
      std::vector<std::string> not_risk;
      for(auto it = o.begin(); it != o.end(); ++it) if(!risk_keys().count(it.key())) not_risk.push_back(it.key());
      std::sort(not_risk.begin(), not_risk.end());
      if(!not_risk.empty()) {
        std::string m;
        for(auto &b : not_risk) m += (m.empty() ? "" : ", ") + b;
        throw TradeConfigError(op + " may hold only risk and short settings, not: " + m);
      }
      for(auto it = o.begin(); it != o.end(); ++it) j[it.key()] = it.value();
      s.overlay = fs::path(op).filename().string();
    }
    std::string ov = s.overlay;
    s = parse(j, path);
    s.overlay = ov; s.raw = j; s.source = path;
    return s;
  }

  // parse(j, path): the settings of a merged JSON object (unknown or secret-like keys are refused)
  static TradeSettings parse(const nlohmann::json &j, const std::string &path) {
    TradeSettings s;
    std::regex secret("key|secret|token|password", std::regex::icase);
    std::vector<std::string> bad, unknown;
    for(auto it = j.begin(); it != j.end(); ++it) if(std::regex_search(it.key(), secret)) bad.push_back(it.key());
    if(!bad.empty()) {
      std::string m;
      for(auto &b : bad) m += (m.empty() ? "" : ", ") + b;
      throw TradeConfigError(path + " must not hold credentials (" + m + "); use the environment instead");
    }
    auto D = [&](const char *k, double &v) {
      if(!j.contains(k)) return;
      v = j[k].get<double>();
      if(j[k].is_number_integer()) s.ints.insert(k);
    };
    auto I = [&](const char *k, long long &v) { if(j.contains(k)) v = j[k].get<long long>(); };
    auto B = [&](const char *k, bool &v) { if(j.contains(k)) v = j[k].get<bool>(); };
    auto S = [&](const char *k, std::string &v) { if(j.contains(k)) v = j[k].get<std::string>(); };
    std::set<std::string> known;
#define K(t, name) known.insert(#name); t(#name, s.name);
    K(D, max_position_dollars) K(D, max_risk_per_trade) K(D, max_total_exposure) K(I, max_open_positions) K(I, max_orders_per_day)
    K(D, max_daily_loss) K(D, min_day_trade_score) K(I, max_volume_rank) K(D, max_spread_pct) K(D, min_depth_usd)
    K(D, max_limit_drift_pct) K(B, require_peak_window) K(I, peak_window_pad_hours) K(S, entry_start) K(S, entry_end)
    K(S, manage_end) K(S, flatten_at) K(B, weekend_trading) K(B, use_plan_size_factor) K(D, split_min_reward_risk)
    K(D, ladder_min_reward_risk) K(S, downtrend_gate) K(S, regime_gate) K(I, max_losses_per_day) K(S, similar_gate) K(I, similar_min_n) K(S, news_gate) K(I, max_api_errors) K(S, live_quote) K(D, virtual_cash) K(D, maker_fee_pct) K(D, taker_fee_pct)
    K(D, slippage_pct) K(D, min_order_dollars) K(D, virtual_min_bar_volume_usd) K(D, virtual_max_spread_pct)
    K(D, virtual_spread_pct) K(D, virtual_fast_range_atr) K(D, virtual_through_pct) K(D, virtual_touch_fill_prob)
    K(D, virtual_participation_pct) K(D, virtual_weekend_liquidity_factor) K(I, virtual_gap_minutes)
    K(D, virtual_max_order_pct_adv) K(D, virtual_max_through_pct) K(D, virtual_api_fail_pct) K(B, goal_enabled)
    K(S, goal_period) K(D, goal_amount) K(D, goal_base_capital) K(S, goal_start) K(I, goal_trades_per_day) K(D, goal_win_rate)
    K(D, goal_reward_risk) K(D, goal_min_risk) K(D, goal_max_risk_pct) K(D, goal_max_day_multiple) K(D, goal_max_carryover_pct)
    K(B, goal_stop_on_day_target) K(D, goal_min_capital_pct) K(D, live_max_position_dollars) K(D, live_max_risk_per_trade)
    K(D, live_max_total_exposure) K(I, live_max_open_positions) K(I, live_max_orders_per_day) K(D, live_max_daily_loss)
    K(D, live_min_day_trade_score) K(S, live_goal_period) K(D, live_goal_amount) K(D, live_goal_base_capital) K(D, live_max_order_dollars) K(I, live_max_orders_per_minute)
    K(D, short_min_score) K(I, short_max_positions) K(D, short_risk_per_trade) K(D, short_max_margin) K(D, short_max_daily_loss)
    K(D, futures_fee_pct) K(D, virtual_futures_cash) K(D, hold_virtual_cash) K(D, hold_plan_dollars)
    K(D, max_target1_pct) K(D, min_target_net_pct) K(I, short_cooldown_days) K(B, short_reanchor_exit)
    K(B, single_entry) K(D, min_net_reward_risk) K(B, stop_on_close) K(D, stop_backstop_pct) K(B, ai_no_rules) K(I, ai_order_keep_min) K(B, ai_shorts)
    K(S, chase_gate) K(D, chase_max_change_24h) K(D, chase_volume_x) K(S, flow_gate) K(D, flow_min_buy_share)
    K(D, flow_min_book_ratio) K(I, flow_window_min) K(S, btc_gate) K(D, btc_drop_4h_pct) K(S, no_long_start) K(S, no_long_end)
    K(S, unlock_gate) K(I, unlock_days_before) K(S, btc_crash_cancel) K(D, btc_crash_pct) K(I, btc_crash_min) K(S, news_exit)
    K(I, bars_net_budget_sec)
#undef K
    known.insert("symbol_denylist");
    known.insert("peak_overlays");
    if(j.contains("peak_overlays")) { check_peak_overlays(j["peak_overlays"], path); s.peak_overlays = j["peak_overlays"]; }
    if(j.contains("symbol_denylist")) for(auto &x : j["symbol_denylist"]) s.symbol_denylist.push_back(product(x.get<std::string>()));
    // production's older trade_settings.json names the virtual account cash paper_cash (oca_public renamed it)
    if(j.contains("paper_cash")) {
      known.insert("paper_cash");
      if(!j.contains("virtual_cash")) {
        s.virtual_cash = j["paper_cash"].get<double>();
        if(j["paper_cash"].is_number_integer()) s.ints.insert("virtual_cash");
      }
    }
    for(auto it = j.begin(); it != j.end(); ++it) if(!known.count(it.key())) unknown.push_back(it.key());
    std::sort(unknown.begin(), unknown.end());
    if(!unknown.empty()) {
      std::string m;
      for(auto &u : unknown) m += (m.empty() ? "" : ", ") + u;
      throw TradeConfigError("unknown settings in " + path + ": " + m);
    }
    if(s.downtrend_gate != "record" && s.downtrend_gate != "block" && s.downtrend_gate != "off")
      throw TradeConfigError("downtrend_gate must be record, block or off, not '" + s.downtrend_gate + "'");
    if(s.max_losses_per_day < 0) throw TradeConfigError("max_losses_per_day must be 0 (off) or more");
    if(!std::isfinite(s.max_target1_pct) || s.max_target1_pct < 0) throw TradeConfigError("max_target1_pct must be 0 (off) or more");
    if(s.short_cooldown_days < 0) throw TradeConfigError("short_cooldown_days must be 0 (off) or more");
    if(!std::isfinite(s.min_target_net_pct) || s.min_target_net_pct < 0) throw TradeConfigError("min_target_net_pct must be 0 (off) or more");
    if(s.news_gate != "record" && s.news_gate != "block" && s.news_gate != "off")
      throw TradeConfigError("news_gate must be record, block or off, not '" + s.news_gate + "'");
    if(s.similar_gate != "record" && s.similar_gate != "block" && s.similar_gate != "off")
      throw TradeConfigError("similar_gate must be record, block or off, not '" + s.similar_gate + "'");
    if(s.similar_min_n < 1) throw TradeConfigError("similar_min_n must be 1 or more");
    for(auto *g : {&s.chase_gate, &s.flow_gate, &s.btc_gate, &s.unlock_gate})
      if(*g != "record" && *g != "block" && *g != "off")
        throw TradeConfigError("chase_gate, flow_gate, btc_gate and unlock_gate must be record, block or off, not '" + *g + "'");
    for(auto *g : {&s.btc_crash_cancel, &s.news_exit})
      if(*g != "act" && *g != "record" && *g != "off")
        throw TradeConfigError(std::string(g == &s.news_exit ? "news_exit" : "btc_crash_cancel") + " must be act, record or off, not '" + *g + "'");
    if(!(s.btc_crash_pct > 0 && s.btc_crash_pct < 100)) throw TradeConfigError("btc_crash_pct must be over 0 and under 100");
    if(s.btc_crash_min < 15) throw TradeConfigError("btc_crash_min must be 15 or more");
    if(s.bars_net_budget_sec < 0) throw TradeConfigError("bars_net_budget_sec must be 0 (no cap) or more");
    if(s.flow_window_min < 5) throw TradeConfigError("flow_window_min must be 5 or more");
    if(s.unlock_days_before < 0) throw TradeConfigError("unlock_days_before must be 0 or more");
    if(s.regime_gate != "record" && s.regime_gate != "block" && s.regime_gate != "off")
      throw TradeConfigError("regime_gate must be record, block or off, not '" + s.regime_gate + "'");
    s.check_limits(path);
    return s;
  }
};

// $OCA_DATA/trading: the settings file, kill switch, lock and ledgers; the trader page in screeners/cip/trader
struct TradePaths {
  std::string data_dir;
  std::string root() const { return data_dir + "/trading"; }
  std::string settings_file() const { return root() + "/trade_settings.json"; }
  std::string kill_file() const { return root() + "/KILL"; }
  std::string live_switch_file() const { return root() + "/live_switch.json"; }
  // the live-only master kill switch (automate/kill_all_oca.sh): the live and live_preview units, "" for other modes
  std::string live_kill_file(const std::string &mode) const {
    return (mode == "live" || mode == "live_preview") ? root() + "/KILL_live" : "";
  }
  // one trader run at a time per mode (<mode dir>/trader.lock): the virtual and live preview units run in the same
  // minute and never share state (11/20: one lock for every mode made live preview skip 225 of 260 cycles)
  std::string lock_file(const std::string &mode) const { return mode_dir(mode) + "/trader.lock"; }
  std::string mode_dir(const std::string &mode) const { return root() + "/coinbase/" + mode; }
  std::string ledger_file(const std::string &mode, const std::string &day) const { return mode_dir(mode) + "/" + day + ".jsonl"; }
  std::string account_file(const std::string &mode) const { return mode_dir(mode) + "/account.json"; }
  std::string plan_file() const { return data_dir + "/screeners/cip/reports/cip_daytrade_top10.csv"; }
  std::string report_dir() const { return data_dir + "/screeners/cip/trader"; }
  void create(const std::string &mode) const { fs::create_directories(mode_dir(mode)); }
};

inline bool trading_disabled() {
  const char *v = getenv(TRADING_DISABLED_ENV);
  std::string s = v ? v : "";
  while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
  return !(s.empty() || s == "0");
}

// The live switch's level: 0 off (missing or unreadable file), 1 preview, 2 live
inline int live_switch_level(const TradePaths &tp) {
  std::ifstream f(tp.live_switch_file());
  if(!f) return 0;
  try {
    nlohmann::json j = nlohmann::json::parse(f);
    std::string lv = j.value("level", std::string("off"));
    return lv == "live" ? 2 : lv == "preview" ? 1 : 0;
  } catch(...) { return 0; }
}
inline std::string live_switch_name(int level) { return level == 2 ? "live" : level == 1 ? "preview" : "off"; }
// Set the switch (atomic rename) and append the change to trading/live_switch.log. The confirm is checked by the caller.
inline void live_switch_set(const TradePaths &tp, int level, const std::string &why, int64_t now) {
  fs::create_directories(tp.root());
  nlohmann::json j = {{"level", live_switch_name(level)}, {"set_at", now}, {"why", why}};
  std::string tmp = tp.live_switch_file() + ".tmp";
  { std::ofstream o(tmp, std::ios::binary | std::ios::trunc); o << j.dump(1) << "\n"; if(!o) throw TradeConfigError("cannot write " + tmp); }
  fs::rename(tmp, tp.live_switch_file());
  std::ofstream log(tp.root() + "/live_switch.log", std::ios::app);
  log << nlohmann::json({{"at", now}, {"level", live_switch_name(level)}, {"why", why}}).dump() << "\n";
}
// The level a mode or command needs: live 2; live_preview, the live check / status, preview-order 1; else 0
inline int live_level_needed(const std::string &mode) { return mode == "live" ? 2 : mode == "live_preview" ? 1 : 0; }
inline void check_live_switch(const TradePaths &tp, int need, const std::string &what) {
  if(need <= 0) return;
  int have = live_switch_level(tp);
  if(have < need)
    throw TradeConfigError(what + " refused: the live switch is " + live_switch_name(have) + " (needs " + live_switch_name(need) +
                           "; oca_trader live-switch " + live_switch_name(need) + " --confirm \"" +
                           (need == 2 ? LIVE_CONFIRM : PREVIEW_CONFIRM) + "\")");
}

// The production gate: off / virtual for every core; paper / live only for the production core (core == "");
// live_preview and live also need the live switch (an AI production core trades live like any other)
inline void check_mode(const std::string &mode, const std::string &core, const TradePaths *tp = nullptr) {
  if(mode != "off" && mode != "virtual" && mode != "paper" && mode != "live" && mode != "live_preview") throw TradeConfigError("unknown mode '" + mode + "'");
  if(trading_disabled()) throw TradeConfigError(std::string(TRADING_DISABLED_ENV) + " is set");
  if(mode == "off" || mode == "virtual") return;
  if(!core.empty()) throw TradeConfigError(mode + " mode refused: core '" + core + "' is not the production core (candidate cores trade virtual only)");
  if(mode == "live" || mode == "live_preview") {
    if(!tp) throw TradeConfigError(mode + " mode refused: no trading folder to read the live switch from");
    check_live_switch(*tp, live_level_needed(mode), mode + " mode");
  }
  if(mode == "live") {
    const char *e = getenv(LIVE_ENV);
    if(!e || std::string(e) != "1") throw TradeConfigError(std::string("live mode refused: ") + LIVE_ENV + " is not 1");
  }
}

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADE_SETTINGS_H__
