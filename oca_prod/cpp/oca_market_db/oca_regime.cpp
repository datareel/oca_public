// ----------------------------------------------------------- //
// C++ Source Code File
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
// oca_regime: the crypto market regime (regime.h; oca_public's python -m oca_market.regime twin).
//
//   oca_regime refresh [--replay DIR --now UNIX]   compute and write $OCAvar/oca_market/regime.json (+ history)
//   oca_regime show                                the current regime's narrative
//
// Live: BTC-USD daily candles (high_days + 210 days), Fear & Greed (alternative.me) and BTC dominance (CoinGecko
// /global) at most once an hour, BTC perpetual funding (Coinbase futures). --replay DIR: btc_daily.jsonl (CANDLE
// rows), slow.json ({fear_greed, fear_greed_label, btc_dominance_pct}), futures.jsonl (FUTURE rows), no network.
// automate/oca_run.sh market_follow runs it after the download pass (the primary download repo only).
// ----------------------------------------------------------- //
#include <sys/time.h>

#include <ctime>
#include <iostream>
#include <string>
#include <vector>

#include "bars.h"
#include "key_source.h"
#include "futures.h"
#include "oca_env.h"
#include "providers.h"
#include "regime.h"

using namespace oca;
using py::Obj;

static Obj live_slow() {
  Obj out = Obj::new_dict();
  out.set("fear_greed", Obj::none()); out.set("fear_greed_label", Obj::str("")); out.set("btc_dominance_pct", Obj::none());
  try {
    auto j = nlohmann::json::parse(http::get_body("https://api.alternative.me/fng/", {{"limit", "1"}, {"format", "json"}}));
    if(j.contains("data") && !j["data"].empty()) {
      auto &d = j["data"][0];
      out.set("fear_greed", Obj::integer(std::stoll(d["value"].get<std::string>())));
      out.set("fear_greed_label", Obj::str(d.value("value_classification", "")));
    }
  } catch(...) {}
  try {
    providers::CoinGecko cg(nullptr, oca::keys::secret("COINGECKO_API_KEY"));
    auto g = cg.call("/global", {});
    if(g.contains("data") && g["data"].contains("market_cap_percentage") && g["data"]["market_cap_percentage"].contains("btc") &&
       g["data"]["market_cap_percentage"]["btc"].is_number())
      out.set("btc_dominance_pct", Obj::number(py::round(g["data"]["market_cap_percentage"]["btc"].get<double>(), 4)));
  } catch(...) {}
  // CoinMarketCap (Basic plan, COINMARKETCAP_API_KEY) fills a missing value (11/24; regime.py cmc_backup's twin)
  std::string key = oca::keys::secret("COINMARKETCAP_API_KEY");   // the environment, else the keys store
  while(!key.empty() && isspace((unsigned char)key.back())) key.pop_back();
  if(key.empty() || (!out.get("fear_greed")->is_none() && !out.get("btc_dominance_pct")->is_none())) return out;
  http::Headers h{{"X-CMC_PRO_API_KEY", key}, {"Accept", "application/json"}};
  if(out.get("fear_greed")->is_none()) {
    try {
      auto j = nlohmann::json::parse(http::get_body("https://pro-api.coinmarketcap.com/v3/fear-and-greed/latest", {}, h));
      if(j.contains("data") && j["data"].is_object() && j["data"].contains("value") && j["data"]["value"].is_number()) {
        std::string lab = j["data"].value("value_classification", ""), t;
        bool up = true;                     // str.title(): Extreme fear -> Extreme Fear
        for(char c : lab) { t += up ? (char)toupper((unsigned char)c) : (char)tolower((unsigned char)c); up = !isalpha((unsigned char)c); }
        out.set("fear_greed", Obj::integer((long long)j["data"]["value"].get<double>()));
        out.set("fear_greed_label", Obj::str(t));
      }
    } catch(...) {}
  }
  if(out.get("btc_dominance_pct")->is_none()) {
    try {
      auto j = nlohmann::json::parse(http::get_body("https://pro-api.coinmarketcap.com/v1/global-metrics/quotes/latest", {}, h));
      if(j.contains("data") && j["data"].is_object() && j["data"].contains("btc_dominance") && j["data"]["btc_dominance"].is_number())
        out.set("btc_dominance_pct", Obj::number(py::round(j["data"]["btc_dominance"].get<double>(), 4)));
    } catch(...) {}
  }
  return out;
}

static Obj funding_of(const std::vector<Obj> &futures, int64_t now) {
  const Obj *perp = trader::contract_for("BTC-USD", futures, now);
  if(perp && perp->get("perpetual") && perp->get("perpetual")->truthy()) {
    const Obj *fr = perp->get("funding_rate");
    return fr ? *fr : Obj::none();
  }
  return Obj::none();
}

int main(int argc, char **argv) {
  std::string cmd = argc > 1 ? argv[1] : "", replay;
  double now_ts = 0;
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    if(a == "--replay" && i + 1 < argc) replay = argv[++i];
    else if(a == "--now" && i + 1 < argc) now_ts = std::stod(argv[++i]);
    else { std::cerr << "oca_regime: unknown argument " << a << "\n"; return 64; }
  }
  if(cmd != "refresh" && cmd != "show") { std::cerr << "usage: oca_regime refresh [--replay DIR --now UNIX] | show\n"; return 64; }
  Env env = load_env();
  std::string folder = env.get("OCAvar", env.var()) + "/oca_market", etc = env.get("OCAetc", env.etc());
  if(cmd == "show") {
    Obj r = regime::read(folder);
    if(r.kind != Obj::DICT) { std::cout << "no regime yet\n"; return 1; }
    std::cout << r.get("narrative")->pystr() << "\n";
    return 0;
  }
  if(!now_ts) { struct timeval tv; gettimeofday(&tv, nullptr); now_ts = (double)tv.tv_sec + tv.tv_usec / 1e6; }
  int64_t now = (int64_t)std::floor(now_ts);
  try {
    regime::Config cfg = regime::read_config(etc);
    std::vector<regime::Bar> bars;
    std::vector<Obj> futures;
    std::function<Obj()> slow;
    if(!replay.empty()) {
      for(auto &r : bars::read_lines(replay + "/btc_daily.jsonl")) bars.push_back({r.s("start").substr(0, 10), r.f("close")});
      for(auto &r : bars::read_lines(replay + "/futures.jsonl")) futures.push_back(py::loads(r.dumps()));
      std::string sp = replay + "/slow.json";
      slow = [sp]() { return py::loads(regime::read_text(sp)); };
    } else {
      providers::MarketData md;
      for(auto &r : md.candles("BTC-USD", "ONE_DAY", now - (std::max(cfg.high_days, cfg.cycle_days) + 210) * 86400, now)) bars.push_back({r.s("start").substr(0, 10), r.f("close")});
      try {
        providers::Coinbase cb;
        cb.now = [now]() { return now; };
        for(auto &r : trader::futures_rows(cb)) futures.push_back(py::loads(r.dumps()));
      } catch(...) {}           // funding is information only
      slow = live_slow;
    }
    Obj fr = Obj::none();
    try { fr = funding_of(futures, now); } catch(...) {}
    Obj r = regime::refresh(bars, etc, folder, now_ts, slow, fr);
    std::cout << r.get("narrative")->pystr() << "\n";
    return 0;
  } catch(const std::exception &e) {
    std::cerr << "oca_regime: " << e.what() << "\n";
    return 1;
  }
}
