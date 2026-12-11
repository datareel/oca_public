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
// oca_cip_validate: replay a past day's CIP day trade list on that day's bars the way the trader trades it
// (validate.h; oca_public's python -m oca_cip --validate twin):
//
//   oca_cip_validate [YYYY-MM-DD|last] [--notional 1000] [--cutoff 00:30] [--confidence-lookback 60] [--replay DIR] [--now UNIX]
//   oca_cip_validate --confidence          only rebuild the confidence model and its pages
//
// Writes screeners/cip/validation/cip_validation_<day>.csv, cip_validation_blocks_<day>.csv, learning.jsonl and
// learning_blocks.jsonl (the day's records replaced), the day's pages (and the latest, and the public copies), then
// the confidence model (cip_confidence.json and its pages). --replay DIR answers candles from DIR/<GRAN>/<PRODUCT>.jsonl
// (CANDLE rows) instead of the providers (tests). Exit 0, 2 = some coins had no bars, 1 = no list for the day.
// ----------------------------------------------------------- //
#include <ctime>
#include <iostream>
#include <string>

#include "../oca_common/oca_args.h"
#include "../oca_common/oca_main_guard.h"
#include "bars.h"
#include "oca_env.h"
#include "providers.h"
#include "validate.h"
#include "cip_public.h"
#include "validation_pages.h"

using namespace oca;
using oca::py::Obj;

int main(int argc, char **argv) {
  std::string day_arg = "last", replay, cutoff = "00:30";
  int confidence_lookback = 60;
  bool only_confidence = false;
  double notional = 1000.0;
  int64_t now = (int64_t)time(nullptr);
  for(int i = 1; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--notional") notional = oca::args::to_num(val(), a);
    else if(a == "--cutoff") cutoff = val();
    else if(a == "--replay") replay = val();
    else if(a == "--now") now = std::stoll(val());
    else if(a == "--confidence-lookback") confidence_lookback = oca::args::to_int(val(), a);
    else if(a == "--confidence") only_confidence = true;
    else if(a.rfind("--", 0) == 0) { std::cerr << "oca_cip_validate: unknown argument " << a << "\n"; return 64; }
    else day_arg = a;
  }
  Env env = load_env();
  cip::validate::Paths paths{env.data};
  int64_t days = day_arg == "last" ? clock::oca_day(now) - 1
                                   : clock::days_from_civil(std::stoi(day_arg.substr(0, 4)), (unsigned)std::stoi(day_arg.substr(5, 2)), (unsigned)std::stoi(day_arg.substr(8, 2)));
  std::unique_ptr<providers::MarketData> md;
  std::unique_ptr<bars::BarStore> store;
  cip::validate::CandleFn candles;
  if(!replay.empty()) {
    candles = [&](const std::string &p, const std::string &g, int hours) {
      std::string path = replay + "/" + g + "/" + p + ".jsonl";
      if(!std::filesystem::exists(path)) throw std::runtime_error(p + " candles: every source failed");
      std::vector<py::Row> out;
      for(auto &r : bars::read_lines(path)) { int64_t t = records::parse_utc(r.s("start")); if(t >= now - (int64_t)hours * 3600 && t < now) out.push_back(r); }
      if(out.empty()) throw std::runtime_error(p + " candles: no data");
      return out;
    };
  } else {
    md.reset(new providers::MarketData());
    store.reset(new bars::BarStore(*md, env.get("OCAvar", env.var())));
    store->now = [now]() { return now; };
    candles = [&](const std::string &p, const std::string &g, int hours) {
      auto r = store->candles(p, g, now - (int64_t)hours * 3600, now);
      if(r.empty()) throw std::runtime_error(p + " candles: no data");
      return r;
    };
  }
  try {
    namespace V = oca::pages::val;
    std::string vdir = paths.validation(), generated;
    {
      clock::Local l = clock::to_et(now);
      char b[40];
      snprintf(b, sizeof(b), "%04d-%02u-%02u %02d:%02d:%02d", l.year, l.month, l.day, l.hour, l.minute, l.second);
      generated = b;
    }
    auto confidence = [&]() {
      Obj model = V::build(vdir, confidence_lookback);
      Obj doc = model;
      doc.set("generated", Obj::str(generated));
      cip::validate::atomic_write_text(vdir + "/cip_confidence.json", doc.dumps(2));
      std::string html = V::render_confidence(model, generated);
      cip::validate::atomic_write_text(vdir + "/cip_confidence.inc.html", html);
      cip::validate::atomic_write_text(vdir + "/cip_confidence.html",
                                       pages::standalone_page(V::CONFIDENCE_TITLE, html, std::string("../css/") + pages::CSS_FILE, V::CONFIDENCE_DESCRIPTION));
    };
    std::filesystem::create_directories(paths.cip() + "/css");
    cip::validate::atomic_write_text(paths.cip() + "/css/" + pages::CSS_FILE, pages::stylesheet_text());
    if(only_confidence) { confidence(); return 0; }
    auto res = cip::validate::validate_day(paths, candles, days, now, notional, cutoff);
    if(!res.have_list) { std::cerr << "oca_cip_validate: no day trade list found for " << res.day << "\n"; confidence(); return 1; }
    cip::validate::write_files(paths, res);
    Obj total = V::summary(res.rows);
    std::vector<Obj> btot = V::block_summary(res.blocks);
    std::string html = V::render_validation(res.day, res.rows, total, res.blocks, btot, notional, res.list_time, generated, res.missing, false);
    cip::validate::atomic_write_text(vdir + "/cip_validation_" + res.day + ".inc.html", html);
    std::string newest;
    for(auto &e : std::filesystem::directory_iterator(vdir)) {
      std::string n = e.path().filename().string();
      if(n.size() == 34 && n.rfind("cip_validation_", 0) == 0 && n.compare(25, 9, ".inc.html") == 0 && n[19] == '-' && n[22] == '-') newest = std::max(newest, n.substr(15, 10));
    }
    if(pages::pub::enabled()) {
      std::string pub = V::render_validation(res.day, res.rows, total, res.blocks, btot, notional, res.list_time, generated, res.missing, true);
      cip::validate::atomic_write_text(vdir + "/cip_validation_" + res.day + "_public.inc.html", pub);
      if(res.day >= newest) cip::validate::atomic_write_text(vdir + "/cip_validation_latest_public.inc.html", pub);
    }
    if(res.day >= newest) {
      cip::validate::atomic_write_text(vdir + "/cip_validation_latest.inc.html", html);
      cip::validate::atomic_write_text(vdir + "/cip_validation_latest.html", pages::standalone_page(std::string(V::VALIDATION_TITLE) + " " + res.day, html,
                                                                                                   std::string("../css/") + pages::CSS_FILE, V::VALIDATION_DESCRIPTION));
    }
    confidence();
    long taken = total.get("taken")->i, wins = total.get("wins")->i;
    std::cout << "validation " << res.day << ": " << taken << " of " << res.rows.size() << " traded, " << wins << " wins; "
              << res.blocks.size() << " block trades; " << res.missing.size() << " without bars\n";
    return res.missing.empty() ? 0 : 2;
  } catch(const std::exception &e) {
    std::cerr << "oca_cip_validate: " << e.what() << "\n";
    return 1;
  }
}
