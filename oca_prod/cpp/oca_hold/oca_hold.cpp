// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/18/2026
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
// oca_hold: one OCA TAM (swing) run on the hold engine (hold.h, tam.h; oca_public's python -m oca_tam twin, the same
// data files). FAM comes next on the same engine.
//
//   oca_hold tam [PRODUCT ...] [--data-dir DIR] [--no-watchlists] [--replay DIR --now UNIX]
//   settings: the defaults, then <data dir>/etc/oca_tam.json or oca_fam.json (cpp/oca_common/model_settings.h, every run)
//
// Writes $OCA_DATA/screeners/tam/reports/ (tam_top10.csv, tam_candidates.csv, tam_plans.json, tam_summary.json,
// archive/), the watch list files under profiles/<user>/reports/tam/, the daily-bar cache
// proc/crypto_market_data/daily/. --replay DIR: recorded market answers (index.json + files) at --now.
// Exit 0 done, 2 done with some coins failed, 1 nothing analyzed, 64 bad arguments.
// ----------------------------------------------------------- //

#include <ctime>
#include <fstream>
#include <iostream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_common/oca_main_guard.h"
#include "oca_env.h"
#include "fam.h"
#include "tam.h"

using namespace oca;
using namespace oca::hold;

struct LiveHold : HoldSource {
  providers::MarketData md;
  bars::BarStore store;
  int64_t now;
  LiveHold(const std::string &var, int64_t n) : store(md, var), now(n) { store.now = [n]() { return n; }; }
  std::vector<py::Row> products() override { auto r = md.products("USD"); store.save_products(r); return r; }
  std::vector<py::Row> candles(const std::string &p, const std::string &g, long long hours) override {
    // daily bars go straight to the providers (the hold engine keeps its own daily cache); others through the bar cache
    auto r = g == "ONE_DAY" ? md.candles(p, g, now - hours * 3600, now) : store.candles(p, g, now - hours * 3600, now);
    if(r.empty()) throw std::runtime_error(p + " candles: no data");
    return r;
  }
  bool fear_greed(Obj &out) override {
    try {
      auto j = nlohmann::json::parse(http::get_body("https://api.alternative.me/fng/", {{"limit", "1"}, {"format", "json"}}));
      if(!j.contains("data") || j["data"].empty()) return false;
      auto &d = j["data"][0];
      out = Obj::new_dict();
      out.set("date", Obj::str(records::utc_iso(std::stoll(d["timestamp"].get<std::string>())).substr(0, 10)));
      out.set("value", Obj::integer(std::stoll(d["value"].get<std::string>())));
      out.set("label", Obj::str(d.value("value_classification", "")));
      return true;
    } catch(...) { return false; }
  }
  std::vector<py::Row> coin_info(int top) override { providers::CoinGecko cg; return cg.markets(top); }
};

// index.json: {"products": FILE, "fear_greed": FILE, "coin_info|250": FILE, "candles|P|G|HOURS": FILE}
struct ReplayHold : HoldSource {
  std::string dir;
  nlohmann::json index;
  int64_t now = 0;
  explicit ReplayHold(const std::string &d) : dir(d) { std::ifstream in(d + "/index.json"); index = nlohmann::json::parse(in); }
  std::vector<py::Row> rows(const std::string &key) {
    if(!index.contains(key)) throw std::runtime_error(key + ": every source failed (not recorded)");
    std::string f = dir + "/" + index[key].get<std::string>();
    return bars::read_lines(f);
  }
  std::vector<py::Row> products() override {      // a run's own snapshot when recorded per run, else the one
    std::string k = "products|" + std::to_string(now);
    return rows(index.contains(k) ? k : "products");
  }
  std::vector<py::Row> candles(const std::string &p, const std::string &g, long long hours) override {
    auto r = rows("candles|" + p + "|" + g + "|" + std::to_string(hours));
    if(r.empty()) throw std::runtime_error(p + " candles: no data");
    return r;
  }
  bool fear_greed(Obj &out) override {
    if(!index.contains("fear_greed")) return false;
    std::ifstream in(dir + "/" + index["fear_greed"].get<std::string>());
    std::stringstream ss;
    ss << in.rdbuf();
    out = py::loads(ss.str());
    return !out.is_none();
  }
  std::vector<py::Row> coin_info(int top) override { return rows("coin_info|" + std::to_string(top)); }
};

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: oca_hold tam|fam [PRODUCT ...] [options]\n"; return 64; }
  std::string model = argv[1], data_dir, replay;
  bool watch = true;
  int64_t now = (int64_t)time(nullptr);
  std::vector<std::string> extra;
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--data-dir") data_dir = val();
    else if(a == "--replay") replay = val();
    else if(a == "--now") now = std::stoll(val());
    else if(a == "--no-watchlists") watch = false;
    else if(a.rfind("--", 0) == 0) { std::cerr << "oca_hold: unknown argument " << a << "\n"; return 64; }
    else { std::string p; if(!normalize_product(a, p)) { std::cerr << "oca_hold: invalid product id " << a << "\n"; return 64; } extra.push_back(p); }
  }
  if(model != "tam" && model != "fam") { std::cerr << "oca_hold: model must be tam or fam\n"; return 64; }
  Env env = load_env();
  if(data_dir.empty()) data_dir = env.data;
  std::unique_ptr<HoldSource> src;
  if(!replay.empty()) { auto *rh = new ReplayHold(replay); rh->now = now; src.reset(rh); }
  else src.reset(new LiveHold(env.get("OCAvar", env.var()), now));
  // the defaults, then <data dir>/etc/oca_<model>.json (read every run: live changes, no restart; no setting flags here)
  auto log = [](const std::string &m) { std::cerr << "oca_hold: " << m << "\n"; };
  TamSettings ts;
  FamSettings fs_;
  if(model == "tam") model_settings::load(data_dir, "oca_tam", settings_fields(ts), nullptr, log);
  else model_settings::load(data_dir, "oca_fam", settings_fields(fs_), nullptr, log);
  TamModel tam(ts);
  FamModel fam(fs_);
  Model &m = model == "fam" ? (Model &)fam : (Model &)tam;
  Runner r(m, data_dir, *src, now);
  try { r.run(extra, watch); }
  catch(const std::exception &e) { std::cerr << "oca_hold: " << e.what() << "\n"; return 1; }
  std::cout << m.product << " run " << r.res.stamp << ": " << r.res.rows.size() << " analyzed, " << r.res.errors() << " failed, "
            << r.res.too_new.size() << " too new, top " << r.res.picks.size() << "\n";
  if(r.res.rows.empty()) return 1;
  return r.res.errors() ? 2 : 0;
}
