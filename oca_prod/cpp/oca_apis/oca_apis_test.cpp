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
// oca_apis_test: the API stack without the network.
//
//   oca_apis_test                     built-in checks (Python repr of floats, quoting, book metrics, registry order)
//   oca_apis_test --repr FILE         one float per line (as Python's repr wrote it): print our repr of each
//   oca_apis_test --replay DIR        the providers on recorded vendor answers (DIR/index.json maps a request
//                                     to its answer file): print every record as JSONL, for the byte comparison
//                                     with oca_public's providers on the same answers (automate/tests/apis_parity.sh)
// ----------------------------------------------------------- //

#include <cmath>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include "providers.h"
#include "py_json.h"
#include "records.h"

using namespace oca;

static int failures = 0;
static void check(bool ok, const std::string &what) {
  std::cout << (ok ? "ok   " : "FAIL ") << what << "\n";
  if(!ok) failures++;
}

// The fixture transport: index.json = {"<url>?<query>": "<file>"}
static providers::Get fixture_get(const std::string &dir) {
  auto index = std::make_shared<nlohmann::json>();
  std::ifstream in(dir + "/index.json");
  *index = nlohmann::json::parse(in);
  return [dir, index](const std::string &url, const http::Params &p, const http::Headers &) {
    std::string key = url + (p.empty() ? "" : "?" + http::urlencode(p));
    if(!index->contains(key)) throw http::HttpError(http::host_of(url), "client", "no fixture for " + key, 404);
    std::ifstream f(dir + "/" + (*index)[key].get<std::string>());
    std::stringstream ss;
    ss << f.rdbuf();
    return providers::json::parse(ss.str());
  };
}

int main(int argc, char **argv) {
  std::string mode = argc > 1 ? argv[1] : "";
  if(mode == "--repr" && argc > 2) {
    std::ifstream in(argv[2]);
    std::string line;
    while(std::getline(in, line)) std::cout << py::repr(std::strtod(line.c_str(), nullptr)) << "\n";
    return 0;
  }
  if(mode == "--replay" && argc > 2) {
    std::string dir = argv[2];
    nlohmann::json plan;
    { std::ifstream in(dir + "/plan.json"); plan = nlohmann::json::parse(in); }
    providers::Get g = fixture_get(dir);
    int64_t now = plan.value("now", (int64_t)1795089600);
    providers::Coinbase cb(g); providers::Kraken kr(g); providers::CoinGecko cg(g);
    cb.now = kr.now = cg.now = [now]() { return now; };
    for(auto &step : plan["steps"]) {
      std::string prov = step["provider"], what = step["call"];
      providers::Provider &p = prov == "coinbase" ? (providers::Provider &)cb : prov == "kraken" ? (providers::Provider &)kr : (providers::Provider &)cg;
      std::vector<py::Row> rows;
      if(what == "products") rows = p.products(step.value("quote", "USD"));
      else if(what == "candles")
        rows = p.candles(step["product_id"], step["granularity"], step["start"].get<int64_t>(), step["end"].get<int64_t>());
      else if(what == "book") rows.push_back(p.book(step["product_id"], step.value("limit", 250)));
      else if(what == "ticker") rows = p.ticker(step["product_ids"].get<std::vector<std::string>>());
      else if(what == "markets") rows = cg.markets(step.value("top", 250));
      for(auto &r : rows) std::cout << r.dumps() << "\n";
    }
    return 0;
  }
  // built-in checks
  check(py::repr(1.0) == "1.0" && py::repr(0.1) == "0.1" && py::repr(1e16) == "1e+16" && py::repr(1e-05) == "1e-05" &&
            py::repr(0.0001) == "0.0001" && py::repr(123456789012345678.0) == "1.2345678901234568e+17" &&
            py::repr(1234567890123456.0) == "1234567890123456.0" && py::repr(-2.5e-07) == "-2.5e-07" &&
            py::repr(NAN) == "NaN" && py::repr(-INFINITY) == "-Infinity" && py::repr(64981.25) == "64981.25" &&
            py::repr(0.00012753245581717177) == "0.00012753245581717177",
        "Python repr of floats");
  check(py::quote("a\"b\\c\né\U0001F600") == "\"a\\\"b\\\\c\\n\\u00e9\\ud83d\\ude00\"", "json.dumps string quoting (ensure_ascii)");
  check(std::isnan(py::num("")) && py::num(" 1.5 ") == 1.5 && std::isnan(py::num("abc")) && py::num("1e3") == 1000,
        "float() of a string");
  py::Row b = records::book_metrics({{100, 1}, {99.6, 2}, {97, 5}}, {{100.2, 1}, {101, 3}});
  check(b.dumps() == "{\"best_bid\": 100.0, \"best_ask\": 100.2, \"mid\": 100.1, \"spread_pct\": 0.19980019980020267, "
                     "\"bid_depth_0.5pct_usd\": 299.2, \"ask_depth_0.5pct_usd\": 100.2, \"bid_depth_2pct_usd\": 299.2, "
                     "\"ask_depth_2pct_usd\": 403.2}",
        "book_metrics as records.book_metrics");
  check(providers::kraken_pair("BTC-USD") == "XBTUSD" && providers::kraken_pair("doge-usd") == "XDGUSD", "kraken pairs");
  bool threw = false;
  try { providers::MarketData m(nlohmann::json::parse("{\"data_api\": {\"book\": [\"binance\"]}}")); }
  catch(const std::invalid_argument &) { threw = true; }
  check(threw, "data_api naming an unknown provider is refused");
  std::cout << (failures ? "FAILED: " + std::to_string(failures) + " check(s)" : std::string("all checks passed")) << "\n";
  return failures ? 1 : 0;
}
