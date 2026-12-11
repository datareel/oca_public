// ----------------------------------------------------------- //
// C++ Source Code File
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
// oca_fetch: the OCA market data stack from the command line (Coinbase, then the data_api fallbacks). Prints the
// records as JSONL, exactly as oca_public writes them; --save writes the bar cache the models and
// oca_market_db --import-cache read.
//
//   oca_fetch products [--quote USD] [--save]
//   oca_fetch candles --product BTC-USD --granularity ONE_HOUR (--day YYYY-MM-DD | --days N | --start T --end T)
//                     (candles always go through the bar cache: closed OCA days are cached, today is fetched fresh)
//   oca_fetch book --product BTC-USD [--limit 250] [--save]
//   oca_fetch ticker --product BTC-USD [--product ETH-USD ...]
//   oca_fetch markets [--top 250]                      CoinGecko market caps and supply
//
//   --order coinbase,kraken    the provider order for this call (default: the settings' data_api, then built in)
//   --settings FILE            the settings JSON (default: $OCA_DATA/etc/oca_settings.json when there)
//
// Times T are UTC ISO (2026-11-18T00:00:00Z). Exit 0 = data printed, 1 = every provider failed, 2 = bad arguments.
// ----------------------------------------------------------- //

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_common/oca_args.h"
#include "../oca_common/oca_main_guard.h"
#include "bars.h"
#include "oca_clock.h"
#include "oca_env.h"
#include "providers.h"

using namespace oca;

static int usage() {
  std::cerr << "usage: oca_fetch products|candles|book|ticker|markets [--product P] [--granularity G] [--day D | --days N"
               " | --start T --end T] [--quote USD] [--limit N] [--top N] [--order a,b] [--settings FILE] [--save]\n";
  return 2;
}

static std::vector<std::string> split(const std::string &s, char c) {
  std::vector<std::string> out;
  std::stringstream ss(s);
  std::string x;
  while(std::getline(ss, x, c)) if(!x.empty()) out.push_back(x);
  return out;
}

int main(int argc, char **argv) {
  if(argc < 2) return usage();
  std::string cmd = argv[1], granularity = "ONE_HOUR", day, start_s, end_s, quote = "USD", settings_path;
  std::vector<std::string> products, order;
  int days = 0, limit = 250, top = 250;
  bool save = false;
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--product") products.push_back(val());
    else if(a == "--granularity") granularity = providers::upper(val());
    else if(a == "--day") day = val();
    else if(a == "--days") days = oca::args::to_int(val(), a);
    else if(a == "--start") start_s = val();
    else if(a == "--end") end_s = val();
    else if(a == "--quote") quote = val();
    else if(a == "--limit") limit = oca::args::to_int(val(), a);
    else if(a == "--top") top = oca::args::to_int(val(), a);
    else if(a == "--order") order = split(val(), ',');
    else if(a == "--settings") settings_path = val();
    else if(a == "--save") save = true;
    else { std::cerr << "oca_fetch: unknown argument " << a << "\n"; return usage(); }
  }
  Env env = load_env();
  if(settings_path.empty() && std::filesystem::exists(env.etc() + "/oca_settings.json"))
    settings_path = env.etc() + "/oca_settings.json";
  nlohmann::json settings = nlohmann::json::object();
  if(!settings_path.empty()) {
    std::ifstream in(settings_path);
    try { settings = nlohmann::json::parse(in); }
    catch(const std::exception &e) { std::cerr << "oca_fetch: " << settings_path << ": " << e.what() << "\n"; return 2; }
  }
  try {
    providers::MarketData md(settings);
    bars::BarStore store(md, env.get("OCAvar", env.var()));
    auto print = [](const std::vector<py::Row> &rows) { for(auto &r : rows) std::cout << r.dumps() << "\n"; };
    if(cmd == "products") {
      auto rows = md.products(quote, order);
      if(save) std::cerr << "saved to " << store.save_products(rows) << "\n";
      print(rows);
    } else if(cmd == "candles") {
      if(products.empty()) return usage();
      int64_t s = 0, e = 0;
      if(!day.empty()) {
        int64_t d = clock::days_from_civil(std::stoi(day.substr(0, 4)), (unsigned)std::stoi(day.substr(5, 2)),
                                           (unsigned)std::stoi(day.substr(8, 2)));
        clock::day_bounds(d, s, e);
      } else if(days > 0) {
        e = providers::now_s();
        int64_t d0, d1;
        clock::day_bounds(clock::oca_day(e) - days, d0, d1);
        s = d0;
      } else {
        s = records::parse_utc(start_s);
        e = records::parse_utc(end_s);
        if(s < 0 || e <= s) return usage();
      }
      for(auto &p : products) {
        if(!order.empty()) {   // a forced order skips the cache's provider choice: fetch straight through
          print(md.candles(p, granularity, s, e, order));
          continue;
        }
        print(store.candles(p, granularity, s, e));
      }
    } else if(cmd == "book") {
      if(products.empty()) return usage();
      for(auto &p : products) {
        py::Row b = md.book(p, limit, order);
        if(save) std::cerr << "saved to " << store.save_book(b) << "\n";
        std::cout << b.dumps() << "\n";
      }
    } else if(cmd == "ticker") {
      if(products.empty()) return usage();
      print(md.ticker(products, order));
    } else if(cmd == "markets") {
      providers::CoinGecko cg;
      print(cg.markets(top));
    } else return usage();
  } catch(const std::invalid_argument &e) {
    std::cerr << "oca_fetch: " << e.what() << "\n";
    return 2;
  } catch(const std::exception &e) {
    std::cerr << "oca_fetch: " << e.what() << "\n";
    return 1;
  }
  return 0;
}
