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
// oca_cone: the crypto forecast cone of each model, CIP (hourly bars), TAM and FAM (daily bars) (cone.h; oca_public's
// python3 -m oca_cone twin):
//
//   oca_cone fit [--model cip|tam|fam] [--history DIR]   samples from the archived lists + bars, fit_selected, write
//                                                   var/oca_cone/forecast_model.json (CIP) or var/oca_cone/<model>/
//   oca_cone backtest [--model M] [--history DIR]   the walk-forward table only
//   oca_cone forecast [--model M] [--reports DIR] [--core NAME]  the cone of every pick of the current list at its
//                                                   run time (CIP: cip_market.json Generated, BTC regime from
//                                                   BTC_Change_24h; TAM / FAM: <model>_summary.json generated, BTC's
//                                                   last daily bar), written to var/oca_db/forecast/<day>.jsonl
//   oca_cone score [--day YYYY-MM-DD]               score the day's horizons (every model) whose time has passed
//
// Test options: --bars-dir DIR (bars from DIR/<PRODUCT>.jsonl, lines [start_utc, close]; daily bars from
// DIR/ONE_DAY/<PRODUCT>.jsonl), --now UNIX, --fit-date YYYY-MM-DD. Hourly bars come through the bar cache
// ($OCA_DATA/var/oca_market), daily bars straight from the providers. The cone describes how
// past outcomes of this setup spread; it is not a price prediction.
// ----------------------------------------------------------- //
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_common/oca_main_guard.h"
#include "bars.h"
#include "cone.h"
#include "feeds.h"
#include "oca_env.h"

using namespace oca;
using namespace oca::cone;
using py::Obj;
namespace fs = std::filesystem;
namespace feeds = ocadb::feeds;

struct BarSource {
  std::string dir;     // --bars-dir (tests)
  std::unique_ptr<providers::MarketData> md;
  std::unique_ptr<bars::BarStore> store;
  int64_t now;
  BarSource(const std::string &var, const std::string &d, int64_t n) : dir(d), now(n) {
    if(dir.empty()) {
      md.reset(new providers::MarketData());
      store.reset(new bars::BarStore(*md, var));
      store->now = [n]() { return n; };
    }
  }
  // (start, close) with start in [start, end), oldest first: hourly through the bar store, daily from the providers
  Bars get(const std::string &product, int64_t start, int64_t end, const std::string &granularity = "ONE_HOUR") {
    Bars out;
    if(!dir.empty()) {
      std::ifstream in(dir + (granularity == "ONE_DAY" ? "/ONE_DAY/" : "/") + product + ".jsonl");
      if(!in) throw std::runtime_error(product + ": no bars file");
      std::string line;
      while(std::getline(in, line)) {
        if(line.find('[') == std::string::npos) continue;
        Obj o = py::loads(line);
        int64_t t = (int64_t)o.list[0].num();
        if(start <= t && t < end) out.push_back({t, o.list[1].num()});
      }
      return out;
    }
    auto rows = granularity == "ONE_DAY" ? md->candles(product, "ONE_DAY", start, end) : store->candles(product, "ONE_HOUR", start, end);
    for(auto &r : rows) out.push_back({records::parse_utc(r.s("start")), r.f("close")});
    return out;
  }
  Bars hourly(const std::string &product, int64_t start, int64_t end) { return get(product, start, end, "ONE_HOUR"); }
};

// BTC's last completed daily bar change (close / previous close - 1), or nothing
static bool btc_daily_change(const Bars &btc, double o, double &out) {
  std::vector<double> done;
  for(auto &b : btc) if((double)b.first + 86400 <= o) done.push_back(b.second);
  if(done.size() < 2 || !(done[done.size() - 2] > 0)) return false;
  out = done.back() / done[done.size() - 2] - 1;
  return true;
}

static std::vector<Sample> samples_from(const std::string &history, BarSource &src, const ModelCfg &mc) {
  std::vector<Sample> out;
  auto lists = archived_lists(history, mc.name);
  if(lists.empty()) return out;
  const std::string &first = lists.begin()->first;
  bool hold = mc.name != "cip";
  int64_t start = date_days(first) * 86400 - (hold ? (mc.rv_bars + 5) : 3) * 86400LL, end = src.now;
  std::map<std::string, Bars> cache;
  Bars btc;
  try { btc = src.get("BTC-USD", start, end, mc.granularity); } catch(const std::exception &e) { std::cerr << "no bars for BTC-USD: " << e.what() << "\n"; }
  for(auto &kv : lists) {
    const ArchivedList &al = kv.second;
    int64_t origin = stamp_et(al.stamp);
    double bchg = 0;
    bool has_b;
    if(hold) has_b = btc_daily_change(btc, (double)origin, bchg);
    else {
      std::vector<double> bp;
      for(auto &b : btc) if(b.first + 3600 <= origin) bp.push_back(b.second);
      has_b = bp.size() > 25;
      if(has_b) bchg = bp.back() / bp[bp.size() - 25] - 1;
    }
    for(auto &row : al.rows) {
      auto it = row.find("Product");
      std::string p = it == row.end() ? "" : it->second;
      if(!cache.count(p)) {
        try { cache[p] = src.get(p, start, end, mc.granularity); }
        catch(const std::exception &e) { std::cerr << "no bars for " << p << ": " << e.what() << "\n"; cache[p] = Bars(); }
      }
      Sample s;
      bool ok = hold ? sample_hold(row, al.stamp, cache[p], has_b ? &bchg : nullptr, mc, s) : sample(row, al.stamp, cache[p], has_b ? &bchg : nullptr, s);
      if(ok) out.push_back(s);
    }
  }
  return out;
}

static std::string read_file(const std::string &p) {
  std::ifstream in(p);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

static void write_atomic(const std::string &path, const std::string &text) {
  fs::create_directories(fs::path(path).parent_path());
  std::string tmp = path + ".tmp";
  { std::ofstream f(tmp, std::ios::binary); f << text; }
  fs::rename(tmp, path);
}

static std::string upper(std::string s) { for(auto &c : s) c = (char)toupper((unsigned char)c); return s; }

// The forecast feed's objects for one list (oca_public oca_db/feeds/forecast.py run_objects)
struct Pick { std::string product; double price, sigma, hours_to_flat; };

static std::vector<Obj> run_objects(const std::string &day, const std::string &stamp, const std::vector<Pick> &picks, const Obj &model_obj,
                                    const std::string &reg, const double *btc_change, const std::string &core, int64_t now,
                                    const ModelCfg &mc) {
  using feeds::make;
  Model model = model_from(model_obj, mc);
  bool cip = mc.name == "cip";
  std::string root = "forecast:" + day, run = cip ? "forecast:" + day + ":run:" + stamp : "forecast:" + day + ":run:" + mc.name + ":" + stamp;
  const Obj *fd = model_obj.kind == Obj::DICT ? model_obj.get("fit_date") : nullptr;
  const Obj *fm = model_obj.kind == Obj::DICT ? model_obj.get("format") : nullptr;
  std::vector<Obj> out;
  out.push_back(make("ForecastDay", root, "", now, "oca_cone",
                     {{"day", Obj::str(day)}, {"forecasts", Obj::integer((long long)picks.size())}, {"model_fit_date", fd ? *fd : Obj::str("")}},
                     "Forecast cones for " + std::to_string(picks.size()) + " picks on " + day + "."));
  out.push_back(make("ForecastRun", run, root, now, "oca_cone",
                     {{"stamp", Obj::str(stamp)}, {"trading_day", Obj::str(day)}, {"core", Obj::str(core)}, {"regime", Obj::str(reg)},
                      {"btc_change_24h", btc_change ? Obj::number(*btc_change) : Obj::none()},
                      {"model_format", fm ? *fm : Obj::integer(MODEL_FORMAT)}, {"model", Obj::str(mc.name)}},
                     upper(mc.name) + " cones of the " + stamp + " list (BTC regime " + reg + ")."));
  const Obj *heads = model_obj.kind == Obj::DICT ? model_obj.get("heads") : nullptr;
  for(auto &p : picks) {
    std::string fid = run + ":" + p.product;
    out.push_back(make("Forecast", fid, run, now, "oca_cone",
                       {{"product_id", Obj::str(p.product)}, {"price", Obj::number(p.price)}, {"sigma", Obj::number(p.sigma)},
                        {"hours_to_flat", Obj::number(p.hours_to_flat)},
                        {"pick", Obj::str(cip ? "cip:" + day + ":run:" + stamp + ":pick:" + p.product : "")}},
                       p.product + " from " + py::repr(p.price) + ", " + (mc.bar_hours == 1 ? "hourly" : "daily") + " volatility " +
                           py::f(100 * p.sigma, 2) + "%."));
    for(int h = 0; h < (int)mc.n(); h++) {
      const std::string &hn = mc.horizons[(size_t)h];
      double hours = horizon_hours(mc, h, p.hours_to_flat);
      std::vector<double> logq = evaluate(model, p.sigma, h, hours, reg, mc.bar_hours), q = to_prices(p.price, logq);
      const Obj *hd = heads && heads->truthy() ? heads->get(hn) : nullptr;
      const Obj *dr = hd ? hd->get("dropped") : nullptr;
      std::string head = (!hd || !hd->truthy() || (dr && dr->truthy())) ? "base" : "model";
      Obj lq = Obj::new_list();
      for(double v : logq) lq.push(Obj::number(v));
      std::vector<std::pair<std::string, Obj>> mem = {{"horizon", Obj::str(hn)}, {"hours", Obj::number(hours)}, {"head", Obj::str(head)},
                                                      {"log_q", lq}};
      for(int i = 0; i < 5; i++) mem.push_back({TAU_KEYS[i], Obj::number(q[i])});
      out.push_back(make("ForecastHorizon", fid + ":" + hn, fid, now, "oca_cone", mem,
                         p.product + " " + hn + ": 80% of past outcomes like this fell between " + py::g(q[0], 6) + " and " +
                             py::g(q[4], 6) + ", median " + py::g(q[2], 6) + " (" + head + " cone)."));
    }
  }
  return out;
}

static Obj score_object(const std::string &horizon_id, double actual, double price, const std::vector<double> &logq,
                        const std::vector<double> &base_logq, const std::string &scored_time, int64_t now) {
  double r = std::log(actual / price);
  bool in80 = logq[0] <= r && r <= logq[4], in50 = logq[1] <= r && r <= logq[3];
  return feeds::make("ForecastScore", horizon_id + ":score", horizon_id, now, "oca_cone",
                     {{"actual", Obj::number(actual)}, {"ret", Obj::number(r)}, {"interval", Obj::number(interval_score(r, logq[0], logq[4]))},
                      {"interval_base", Obj::number(interval_score(r, base_logq[0], base_logq[4]))}, {"in80", Obj::boolean(in80)},
                      {"in50", Obj::boolean(in50)}, {"scored_time", Obj::str(scored_time)}},
                     "Actual " + py::g(actual, 6) + " (" + py::f(100 * r, 2, true) + "%): " + (in80 ? "inside" : "outside") + " the 80% band.");
}

static int64_t et_text_utc(const std::string &gen) {   // YYYY-MM-DD HH:MM:SS (ET) -> UTC
  return clock::et_to_utc(std::stoi(gen.substr(0, 4)), (unsigned)std::stoi(gen.substr(5, 2)), (unsigned)std::stoi(gen.substr(8, 2)),
                          std::stoi(gen.substr(11, 2)), std::stoi(gen.substr(14, 2)), std::stoi(gen.substr(17, 2)));
}
static std::string et_text_stamp(const std::string &gen) {
  return gen.substr(0, 4) + gen.substr(5, 2) + gen.substr(8, 2) + "_" + gen.substr(11, 2) + gen.substr(14, 2) + gen.substr(17, 2);
}

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: oca_cone fit|backtest|forecast|score [--model cip|tam|fam] [options]\n"; return 2; }
  std::string cmd = argv[1], history, reports, bars_dir, fit_date, stamp, core = "public", day, model_name = "cip";
  int64_t now = (int64_t)time(nullptr);
  for(int i = 2; i < argc; i++) {
    std::string a = argv[i];
    auto val = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    if(a == "--history") history = val();
    else if(a == "--reports") reports = val();
    else if(a == "--bars-dir") bars_dir = val();
    else if(a == "--now") now = std::stoll(val());
    else if(a == "--fit-date") fit_date = val();
    else if(a == "--stamp") stamp = val();
    else if(a == "--core") core = val();
    else if(a == "--day") day = val();
    else if(a == "--model") model_name = val();
    else if(a == "--feed") {}
    else { std::cerr << "oca_cone: unknown argument " << a << "\n"; return 2; }
  }
  if(model_name != "cip" && model_name != "tam" && model_name != "fam") { std::cerr << "oca_cone: --model must be cip, tam or fam\n"; return 2; }
  const ModelCfg &mc = model_cfg(model_name);
  Env env = load_env();
  std::string var = env.get("OCAvar", env.var()), screeners = env.get("OCAscreeners", env.data + "/screeners");
  if(history.empty()) history = screeners + "/" + model_name + "/reports/archive/history";
  if(reports.empty()) reports = screeners + "/" + model_name + "/reports";
  std::string model_path = var + "/oca_cone/" + (model_name == "cip" ? "" : model_name + "/") + "forecast_model.json";
  BarSource src(var, bars_dir, now);
  try {
    if(cmd == "fit" || cmd == "backtest") {
      std::vector<Sample> samples = samples_from(history, src, mc);
      if(cmd == "backtest") {
        Obj o = Obj::new_dict();
        o.set("model", Obj::str(model_name));
        o.set("samples", Obj::integer((long long)samples.size()));
        o.set("backtest", backtest(samples, 5, mc));
        std::cout << o.dumps(1) << "\n";
        return 0;
      }
      if(fit_date.empty()) fit_date = clock::day_string(clock::oca_day(now));
      Obj model = fit_selected(samples, fit_date, mc);
      write_atomic(model_path, sorted_keys(model).dumps(1));
      Obj summary = Obj::new_dict();
      for(auto &kv : model.get("heads")->dict) {
        Obj h = Obj::new_dict();
        for(auto &x : kv.second.dict) if(x.first != "lean") h.set(x.first, x.second);
        summary.set(kv.first, h);
      }
      std::cout << summary.dumps(1) << "\n";
      return 0;
    }
    if(cmd == "forecast") {
      Obj model_obj = fs::exists(model_path) ? py::loads(read_file(model_path)) : Obj::none();
      Model model = model_from(model_obj, mc);
      if(model_name != "cip") {
        // TAM / FAM: the origin is the run time (<model>_summary.json generated), the regime BTC's last daily bar
        Obj summary = py::loads(read_file(reports + "/" + model_name + "_summary.json"));
        const Obj *g = summary.kind == Obj::DICT ? summary.get("generated") : nullptr;
        if(!g || g->text().size() < 19) throw std::runtime_error(reports + "/" + model_name + "_summary.json: no generated");
        int64_t o = et_text_utc(g->text());
        std::string run_stamp = et_text_stamp(g->text());
        int64_t start = o - (int64_t)(mc.rv_bars + 5) * 86400;
        double btc = 0;
        bool has_btc = false;
        try { has_btc = btc_daily_change(src.get("BTC-USD", start, o, "ONE_DAY"), (double)o, btc); }
        catch(const std::exception &e) { std::cerr << "no bars for BTC-USD: " << e.what() << "\n"; }
        std::string reg = regime(has_btc ? &btc : nullptr);
        CsvDicts rows = dict_rows(read_file(reports + "/" + model_name + "_top10.csv"));
        std::vector<Pick> picks;
        for(auto &r : rows) {
          std::string p = r["Product"];
          Bars b;
          try { b = src.get(p, start, o, "ONE_DAY"); } catch(const std::exception &e) { std::cerr << "no bars for " << p << ": " << e.what() << "\n"; continue; }
          std::vector<double> closes;
          for(auto &x : b) if(x.first + 86400 <= o) closes.push_back(x.second);
          if(closes.empty() || !(closes.back() > 0)) continue;
          std::vector<double> tail(closes.size() > (size_t)mc.rv_bars + 1 ? closes.end() - (mc.rv_bars + 1) : closes.begin(), closes.end());
          picks.push_back({p, closes.back(), sigma(tail, mc.rv_bars), 0.0});
        }
        std::string d = clock::day_string(clock::oca_day(o)), path;
        size_t n = feeds::append(var, "forecast", d, run_objects(d, run_stamp, picks, model_obj, reg, has_btc ? &btc : nullptr, core, now, mc), path);
        std::cout << model_name << " " << picks.size() << " picks -> " << path << ": " << n << " new objects\n";
        return 0;
      }
      // CIP: the origin is the list's run time (cip_market.json Generated, ET); the regime its BTC_Change_24h
      Obj market = py::loads(read_file(reports + "/cip_market.json"));
      if(market.kind != Obj::DICT || !market.get("Generated") || !market.get("Trading_Day"))
        throw std::runtime_error(reports + "/cip_market.json: no Generated or Trading_Day");
      std::string gen = market.get("Generated")->text();
      int64_t o = et_text_utc(gen);
      std::string run_stamp = et_text_stamp(gen);
      if(!stamp.empty() && stamp != run_stamp) std::cerr << "oca_cone: --stamp " << stamp << " ignored: the list's run is " << run_stamp << "\n";
      const Obj *bc = market.get("BTC_Change_24h");
      double btc = bc && !bc->is_none() ? bc->num() : NAN;
      bool has_btc = bc && !bc->is_none();
      std::string reg = regime(has_btc ? &btc : nullptr);
      std::string list_day = market.get("Trading_Day")->pystr().substr(0, 10);
      double htf = (double)(clock::flatten_at(date_days(list_day)) - o) / 3600;
      CsvDicts rows = dict_rows(read_file(reports + "/cip_daytrade_top10.csv"));
      std::vector<Pick> picks;
      for(auto &r : rows) {
        std::string p = r["Product"];
        Bars b;
        try { b = src.hourly(p, o - 3 * 86400, o); } catch(const std::exception &e) { std::cerr << "no bars for " << p << ": " << e.what() << "\n"; continue; }
        std::vector<double> closes;
        for(auto &x : b) if(x.first + 3600 <= o) closes.push_back(x.second);
        if(closes.empty() || !(closes.back() > 0)) continue;   // no closed bar (or a bad one): no cone
        std::vector<double> tail(closes.size() > (size_t)RV_BARS + 1 ? closes.end() - (RV_BARS + 1) : closes.begin(), closes.end());
        picks.push_back({p, closes.back(), sigma(tail), htf});
      }
      std::string path;
      size_t n = feeds::append(var, "forecast", list_day, run_objects(list_day, run_stamp, picks, model_obj, reg, has_btc ? &btc : nullptr, core, now, mc), path);
      for(auto &p : picks) {
        Obj cone = Obj::new_dict();
        for(int h = 0; h < NH; h++) {
          std::vector<double> q = to_prices(p.price, evaluate(model, p.sigma, h, horizon_hours(h, p.hours_to_flat), reg));
          Obj c = Obj::new_dict();
          for(int i = 0; i < 5; i++) c.set(TAU_KEYS[i], Obj::number(py::round(q[i], 6)));
          cone.set(HORIZONS[h], c);
        }
        std::cout << p.product << " " << cone.dumps() << "\n";
      }
      std::cout << path << ": " << n << " new objects\n";
      return 0;
    }
    if(cmd == "score") {
      if(day.empty()) day = clock::day_string(clock::oca_day(now));
      std::string path = var + "/oca_db/forecast/" + day + ".jsonl";
      std::vector<Obj> rows;
      { std::ifstream in(path); std::string line; while(std::getline(in, line)) if(line.find('{') != std::string::npos) rows.push_back(py::loads(line)); }
      std::map<std::string, Obj> forecasts, runs;
      std::set<std::string> have;
      for(auto &r : rows) {
        std::string c = r.get("class")->text(), id = r.get("event_id")->text();
        have.insert(id);
        if(c == "Forecast") forecasts[id] = r;
        else if(c == "ForecastRun") runs[id] = r;
      }
      std::map<std::pair<std::string, std::string>, Bars> cache;
      std::vector<Obj> out;
      for(auto &r : rows) {
        if(r.get("class")->text() != "ForecastHorizon") continue;
        std::string hid = r.get("event_id")->text();
        if(have.count(hid + ":score")) continue;
        const Obj &f = forecasts[r.get("parent")->text()];
        const Obj &run = runs[f.get("parent")->text()];
        const Obj *mo = run.get("model");
        std::string mdl = mo && !mo->text().empty() ? mo->text() : "cip";
        const ModelCfg &rc = model_cfg(mdl);
        int64_t bar = (int64_t)(rc.bar_hours * 3600);
        int64_t origin = stamp_et(run.get("stamp")->text());
        std::string h = r.get("horizon")->text();
        double hours = r.get("hours")->num();
        int64_t end = h == "flat" ? clock::flatten_at(date_days(run.get("trading_day")->text())) : origin + (int64_t)(hours * 3600);
        if(end > now) continue;
        std::string p = f.get("product_id")->text();
        auto key = std::make_pair(p, mdl);
        if(!cache.count(key)) {
          try { cache[key] = src.get(p, origin - 2 * bar, now, rc.granularity); } catch(const std::exception &) { cache[key] = Bars(); }
        }
        const std::pair<int64_t, double> *last = nullptr;
        for(auto &b : cache[key]) if(b.first + bar <= end && b.first + bar > origin) last = &b;
        if(!last || !(last->second > 0)) continue;   // a bad bar: scored on a later run
        std::vector<double> logq;
        for(auto &x : r.get("log_q")->list) logq.push_back(x.num());
        std::vector<double> base = baseline(f.get("sigma")->num(), hours / rc.bar_hours);
        out.push_back(score_object(hid, last->second, f.get("price")->num(), logq, base, records::utc_iso(last->first + bar), now));
      }
      std::string p2;
      size_t n = feeds::append(var, "forecast", day, out, p2);
      std::cout << p2 << ": " << n << " horizons scored\n";
      return 0;
    }
    std::cerr << "oca_cone: unknown command " << cmd << "\n";
    return 2;
  } catch(const std::exception &e) {
    std::cerr << "oca_cone: " << e.what() << "\n";
    return 1;
  }
}
