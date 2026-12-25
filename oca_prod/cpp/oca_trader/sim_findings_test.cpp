// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/23/2026
// Date Last Modified: 12/23/2026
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
// sim_findings_test: the 12/23 simulator night's trader findings (oca_public python/oca_trader/tests/
// test_sim_findings.py's twin): btc_crash_cancel (working buys cancelled on a fast BTC drop), news_exit (a held coin
// sold on a hack headline), bars_fallback.h (no download retries once the providers are down; market_follow's cache)
// and the new settings' checks. Virtual broker only, no network.
//
//   sim_findings_test [DIR]     (a scratch folder; default $OCA_DATA/sim_findings_test); exit 0 = every check passed
// ----------------------------------------------------------- //
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <map>

#include "bars_fallback.h"
#include "trader.h"

using namespace oca;
using namespace oca::trader;

static int bad = 0, good = 0;
#define CHECK(cond, what) do { if(cond) good++; else { bad++; std::cout << "FAIL " << what << "\n"; } } while(0)

static const int64_t D0 = clock::days_from_civil(2026, 10, 21) * 86400;   // 2026-10-21 00:00 UTC; EDT = UTC-4
static int64_t et(int h, int m) { return D0 + (h + 4) * 3600 + m * 60; }
static std::string z(int64_t t) {
  int64_t d = t / 86400, s = t % 86400;
  return clock::day_string(d) + "T" + [&] { char b[16]; snprintf(b, sizeof(b), "%02d:%02d:%02dZ", (int)(s / 3600), (int)(s / 60 % 60), (int)(s % 60)); return std::string(b); }();
}

static bool refuses(const std::string &file, const std::string &text) {
  { std::ofstream f(file); f << text; }
  try { TradeSettings::load(file); } catch(const TradeConfigError &) { return true; }
  return false;
}

// test_trader.py's PAPER_COMPAT: fill at the limit when touched, no volume cap, no spread, no fast-market rule
static TradeSettings TS() {
  TradeSettings s;
  s.virtual_through_pct = 0; s.virtual_touch_fill_prob = 1; s.virtual_participation_pct = 1e9; s.virtual_fast_range_atr = 1e9;
  s.virtual_max_spread_pct = 1e9; s.virtual_spread_pct = 0; s.virtual_min_bar_volume_usd = 0; s.virtual_gap_minutes = 1000000;
  s.virtual_weekend_liquidity_factor = 1;
  return s;
}

// test_trader.py's Bars: 5 minute bars at 100 from 07:00 ET to the clock (the last one still forming), overrides by start
struct FakeBars {
  int64_t *now;
  std::map<int64_t, std::vector<double>> moves;
  Bars operator()(const std::string &) const {
    Bars b;
    for(int64_t t = et(7, 0); t <= *now; t += 300) {
      auto m = moves.find(t);
      std::vector<double> o = m != moves.end() ? m->second : std::vector<double>{100, 100.1, 99.9, 100};
      b.time.push_back(t); b.open.push_back(o[0]); b.high.push_back(o[1]); b.low.push_back(o[2]); b.close.push_back(o[3]);
      b.volume.push_back(1e6);
    }
    return b;
  }
};

static void write_plan(const std::string &path) {
  std::ofstream f(path);
  f << "DT_Rank,Trading_Day,Product,Day_Trade_Score,Collapse_Risk,Reference_Price,Entry_Style,Buy_Start,Add_Price,Stop_Exit,"
       "Average_Entry,Sell_Target_1,Sell_Target_2,Sell_Target_3,Sell_Target_4,Reward_Risk,Direction,Daily_Trend,Peak_Start_How,"
       "Peak_End_How,Weekend,Size_Factor,Volume_Rank,Spread_Pct,Bid_Depth_2pct,Ask_Depth_2pct\n"
       "1,2026-10-21,SOL-USD,60,Low,100,Full size,99,97,94,98,101.5,104,105,106,1.5,Bullish,Bullish,57,61,False,1.0,5,0.05,500000,400000\n";
}

// BTC 5 minute bars in market_follow's cache, the last one closing at end (unix)
static void btc_bars(const std::string &mdir, const std::vector<double> &closes, int64_t end) {
  std::string d = mdir + "/candles/FIVE_MINUTE/2026-10-21";
  std::filesystem::create_directories(d);
  std::ofstream f(d + "/BTC-USD.jsonl");
  for(size_t i = 0; i < closes.size(); i++) {
    int64_t t = end - 300 * (int64_t)(closes.size() - i);
    char b[256];
    snprintf(b, sizeof(b), "{\"product_id\": \"BTC-USD\", \"start\": \"%s\", \"open\": %.4f, \"high\": %.6f, \"low\": %.6f, \"close\": %.4f, \"volume\": 1.0}\n",
             z(t).c_str(), closes[i], closes[i] * 1.001, closes[i] * 0.999, closes[i]);
    f << b;
  }
}

static void hack_news(const std::string &path, const std::string &product = "SOL-USD", const std::string &tag = "hack", int weight = 3,
                      const std::string &tone = "bearish") {
  std::ofstream f(path);
  f << "{\"items\": [{\"id\": \"n1\", \"time\": \"2026-10-21T14:12:00Z\", \"source\": \"ex\", \"title\": \"Solana bridge exploit drains $40 million in a hack\", "
       "\"url\": \"\", \"tone\": \"" << tone << "\", \"weight\": " << weight << ", \"tags\": [\"" << tag << "\"], \"products\": [\"" << product
    << "\"], \"market_wide\": false}]}";
}

struct Env {
  std::string root, plan, mdir;
  TradePaths tp;
  int64_t now = et(10, 0);
  FakeBars bars{&now, {}};
  explicit Env(const std::string &r) : root(r), plan(r + "/plan.csv"), mdir(r + "/var/oca_market"), tp{r} {
    std::filesystem::create_directories(r);
    tp.create("virtual");
    write_plan(plan);
  }
  // test_trader.py's make_trader: a new Trader on the files (the ledger and the account) at the clock
  std::string cycle(const TradeSettings &s, const std::string &news = "", bool market = true) {
    int64_t t = now;
    VirtualBroker b(tp.account_file("virtual"), s, [t]() { return t; });
    FakeBars fb = bars;
    Trader tr("virtual", s, tp, &b, plan, [fb](const std::string &p) { return fb(p); }, [t]() { return t; }, [](int) {});
    tr.log = [](const std::string &) {};
    if(market) tr.regime_file = mdir + "/regime.json";
    tr.news_file = news;
    return tr.cycle();
  }
  Ledger ledger() const { return Ledger(tp.ledger_file("virtual", "2026-10-21"), [this]() { return now; }); }
  std::vector<Obj> events(const std::string &e) const {
    std::vector<Obj> out;
    for(auto &r : ledger().records) if(r.get("event") && r.get("event")->pystr() == e) out.push_back(r);
    return out;
  }
};

int main(int argc, char **argv) {
  const char *od = getenv("OCA_DATA");
  if(argc < 2 && !od) { std::cerr << "usage: sim_findings_test DIR (or OCA_DATA set to a scratch folder)\n"; return 2; }
  std::string dir = argc >= 2 ? std::string(argv[1]) : std::string(od) + "/sim_findings_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);

  // ---- the settings ----
  {
    TradeSettings s;
    CHECK(s.btc_crash_cancel == "act" && s.btc_crash_pct == 2.0 && s.btc_crash_min == 60 && s.news_exit == "act" && s.bars_net_budget_sec == 30,
          "the defaults: act, 2%, 60 min, act, 30 s");
    std::string f = dir + "/ts.json";
    for(const char *t : {"{\"btc_crash_cancel\": \"block\"}", "{\"news_exit\": \"yes\"}", "{\"btc_crash_pct\": 0}", "{\"btc_crash_min\": 5}",
                         "{\"bars_net_budget_sec\": -1}"})
      CHECK(refuses(f, t), std::string("refused: ") + t);
    CHECK(!refuses(f, "{\"btc_crash_cancel\": \"record\", \"news_exit\": \"off\", \"btc_crash_pct\": 3.5, \"btc_crash_min\": 30, \"bars_net_budget_sec\": 0}"),
          "the new keys load");
  }

  // ---- btc_crash_cancel act: the working buy is cancelled, nothing new placed ----
  {
    Env e(dir + "/crash");
    btc_bars(e.mdir, std::vector<double>(12, 100.0), et(10, 0));
    CHECK(e.cycle(TS()).find("entered SOL-USD") != std::string::npos, "10:00 entered");
    CHECK(e.ledger().state().open_orders("SOL-USD", "entry").size() == 1, "one working buy");
    btc_bars(e.mdir, {100, 100, 100, 100, 100, 100, 100, 100, 99.5, 98.8, 98.0, 97.5}, et(10, 20));
    e.now = et(10, 25);
    std::string out = e.cycle(TS());
    CHECK(out.rfind("BTC -2.6% from its 60 minute high", 0) == 0, "10:25 note: " + out);
    CHECK(e.ledger().state().open_orders().empty(), "no working order left");
    auto c = e.events("cancel_requested");
    CHECK(c.size() == 1 && c[0].get("reason")->pystr() == "BTC -2.6% from its 60 minute high: alts fall with it", "the cancel's reason");
  }
  // ---- btc_crash_cancel record: the buy goes on, one btc_crash line ----
  {
    Env e(dir + "/crash_record");
    TradeSettings s = TS();
    s.btc_crash_cancel = "record";
    btc_bars(e.mdir, {100, 100, 100, 100, 100, 100, 100, 100, 99.5, 98.8, 98.0, 97.5}, et(10, 0));
    CHECK(e.cycle(s).find("entered SOL-USD") != std::string::npos, "record: entered");
    e.now = et(10, 2);
    e.cycle(s);
    CHECK(e.events("btc_crash").size() == 1, "record: one btc_crash line");
    CHECK(e.ledger().state().open_orders("SOL-USD", "entry").size() == 1, "record: the buy still works");
  }
  // ---- the crash read ----
  {
    std::string m = dir + "/crash_read";
    btc_bars(m, {100, 90}, et(10, 0));
    CHECK(std::isnan(early::btc_crash(m, et(10, 0), 60)), "2 bars: no read");
    btc_bars(m, {100, 100, 100, 100, 100, 100, 100, 100, 95, 95, 95, 95}, et(9, 30));
    CHECK(std::isnan(early::btc_crash(m, et(10, 0), 60)), "the newest bar closed 30 minutes ago: no read");
    CHECK(std::fabs(early::btc_crash(m, et(9, 30), 60) - (95.0 / 100.1 - 1)) < 1e-12, "the last close against the window's high");
    CHECK(std::isnan(early::btc_crash("", et(10, 0), 60)), "no market folder: no read");
  }

  // ---- news_exit ----
  auto hold_sol = [](Env &e) {
    e.cycle(TS());
    e.bars.moves[et(10, 0)] = {100, 100.1, 98.6, 99.8};      // the buy at 99 fills
    e.now = et(10, 10);
    e.cycle(TS());
    return e.ledger().state().holds("SOL-USD");
  };
  {
    Env e(dir + "/news");
    CHECK(hold_sol(e), "SOL held");
    std::string news = e.root + "/breaking.json";
    hack_news(news);
    e.now = et(10, 15);
    e.cycle(TS(), news, false);
    auto ne = e.events("news_exit");
    CHECK(ne.size() == 1 && ne[0].get("product")->pystr() == "SOL-USD" && ne[0].get("item")->pystr() == "n1" &&
          ne[0].get("mode")->pystr() == "act" && ne[0].get("result")->pystr().rfind("sold ", 0) == 0, "act: sold at the market");
    DayState st = e.ledger().state();
    CHECK(st.open_orders("SOL-USD", "exit").empty() && (!st.open_orders("SOL-USD", "flatten").empty() || !st.holds("SOL-USD")),
          "the exits cancelled, a flatten order out");
    e.now = et(10, 20);
    e.cycle(TS(), news, false);
    CHECK(e.events("news_exit").size() == 1, "once");
  }
  {
    Env e(dir + "/news_weak");
    CHECK(hold_sol(e), "SOL held (weaker headlines)");
    std::string news = e.root + "/breaking.json";
    e.now = et(10, 15);
    hack_news(news, "SOL-USD", "outage"); e.cycle(TS(), news, false);
    hack_news(news, "SOL-USD", "hack", 2); e.cycle(TS(), news, false);
    hack_news(news, "SOL-USD", "hack", 3, "bullish"); e.cycle(TS(), news, false);
    hack_news(news, "BTC-USD"); e.cycle(TS(), news, false);
    CHECK(e.events("news_exit").empty(), "no exit on an outage tag, weight 2, a bullish tone or another coin");
    hack_news(news);
    TradeSettings off = TS(); off.news_exit = "off";
    e.cycle(off, news, false);
    CHECK(e.events("news_exit").empty(), "off: nothing");
    TradeSettings rec = TS(); rec.news_exit = "record";
    e.cycle(rec, news, false);
    e.cycle(rec, news, false);
    auto ne = e.events("news_exit");
    CHECK(ne.size() == 1 && ne[0].get("result")->pystr() == "recorded" && e.ledger().state().holds("SOL-USD"), "record: one line, still held");
  }

  // ---- bars_fallback.h ----
  auto cache_rows = [](const std::string &m, const std::string &product, int64_t end, int n) {
    std::string d = m + "/candles/FIVE_MINUTE/" + clock::day_string(clock::oca_day(end - 1));
    std::filesystem::create_directories(d);
    std::ofstream f(d + "/" + product + ".jsonl", std::ios::app);
    for(int i = 0; i < n; i++)
      f << "{\"product_id\": \"" << product << "\", \"start\": \"" << z(end - 300 * (n - i)) << "\", \"open\": 1.0, \"high\": 1.0, \"low\": 1.0, \"close\": "
        << (1.0 + i) << ", \"volume\": 1.0}\n";
  };
  {
    std::string m = dir + "/fallback";
    int64_t now = D0 + 86400 + 1 * 3600 + 30 * 60;           // 2026-10-22 01:30 UTC = 21:30 ET on 10/21
    for(const char *p : {"DOGE-USD", "SOL-USD"}) cache_rows(m, p, now - 300, 6);
    std::vector<std::string> calls, logs;
    fallback::CycleBars<std::vector<py::Row>> cb;
    cb.fetch = [&](const std::string &p) -> std::vector<py::Row> { calls.push_back(p); throw std::runtime_error("every provider failed (coinbase: 503, kraken: 520)"); };
    cb.to_frame = [](const std::vector<py::Row> &r) { return r; };
    cb.market_dir = m; cb.budget_sec = 30; cb.now = now;
    cb.log = [&](const std::string &s) { logs.push_back(s); };
    auto rows = cb("DOGE-USD");
    std::string cl;
    for(auto &r : rows) cl += py::repr(r.f("close")) + " ";
    CHECK(cl == "1.0 2.0 3.0 4.0 5.0 6.0 ", "the cached rows, oldest first: " + cl);
    CHECK(!cb("SOL-USD").empty() && calls.size() == 1, "no second download this cycle");
    CHECK(!logs.empty() && logs[0] == "DOGE-USD: no fresh bars (every provider failed (coinbase: 503, kraken: 520)), using the cache from 21:25",
          "the log line: " + (logs.empty() ? std::string() : logs[0]));
    bool threw = false;
    try { cb("XRP-USD"); } catch(const std::runtime_error &) { threw = true; }
    CHECK(threw, "nothing cached: an error");
  }
  {
    std::string m = dir + "/fallback2";
    int64_t now = et(10, 0);
    cache_rows(m, "SOL-USD", now - 40 * 60, 6);                // the newest bar closed 40 minutes ago
    std::vector<double> ticks = {0.0, 31.0, 100.0, 100.0};
    size_t k = 0;
    std::vector<std::string> calls;
    fallback::CycleBars<std::string> cb;
    cb.fetch = [&](const std::string &p) { calls.push_back(p); return "fresh " + p; };
    cb.to_frame = [](const std::vector<py::Row> &) { return std::string("cache"); };
    cb.market_dir = m; cb.budget_sec = 30; cb.now = now;
    cb.mono = [&]() { return ticks[k++]; };
    CHECK(cb("ETH-USD") == "fresh ETH-USD", "under the budget: downloaded");
    std::string err;
    try { cb("SOL-USD"); } catch(const std::runtime_error &e) { err = e.what(); }
    CHECK(err.find("spent its 30 s") != std::string::npos && calls.size() == 1, "over the budget, stale cache: an error, no download");
    fallback::CycleBars<std::string> nocap = cb;
    nocap.budget_sec = 0; nocap.spent = 0;
    CHECK(nocap("SOL-USD") == "fresh SOL-USD", "budget 0: no cap");
  }

  std::cout << "sim findings test: " << good << " passed, " << bad << " failed\n";
  return bad ? 1 : 0;
}
