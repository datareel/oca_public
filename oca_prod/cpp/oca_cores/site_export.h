// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/04/2026
// Date Last Modified: 12/04/2026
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
// site_export.h: the ocacore.com site export (12/04/2026, claude_code_docs OCA_OCACORE_SITE_EXPORT_HANDOFF_20261204.md).
// The public AI trader cores' results in the shared `ocacore-site/1` file that https://ocacore.com/ draws on its home
// page strip and the /crypto/ cores panel (websites tools/ocacore/SITE_EXPORT_CONTRACT.md has the format). oca_public
// python/oca_cores/site_export.py's twin, byte for byte (automate/tests/site_export_parity.py).
//
//   oca_cores site [--data MAIN] [--out FILE] [--now EPOCH]
//
// Reads each listed core's book (trading/coinbase/<book>/account.json, its day ledgers, hold_book.json for TAM / FAM),
// the CIP trader report (screeners/cip/trader/cip_trader_trades.csv, cip_trader_days.csv, cip_trader.json) and an AI
// core's agent/<day>/decisions.jsonl, costs.jsonl and decision files. Writes only $OCA_DATA/ocacore/oca_cores.json
// (main root; .tmp then rename). The cores: DEFAULT_CORES, or $OCA_DATA/etc/ocacore_site.json {"cores": [...]}.
// the owner's own core is never exported (PRIVATE_CORES: behind his User Login on the site).
// Public file only: no exchange or order ids, keys, policy files, prompts, file paths or host names. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CORES_SITE_EXPORT_H__
#define __OCA_CORES_SITE_EXPORT_H__

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "../oca_common/oca_clock.h"
#include "py_fmt.h"
#include "py_json.h"
#include "pyobj.h"
#include "registry.h"
#include "scoreboard.h"

namespace oca {
namespace cores {
namespace site {

using py::Obj;
using oj = nlohmann::ordered_json;
using ostr = std::optional<std::string>;

static const char *SCHEMA = "ocacore-site/1";
static const char *PRODUCTION_CORE = "@production";
static const size_t MAX_CORES = 12, MAX_DAYS = 400, MAX_TRADES = 50, MAX_TEXT = 300;
static const double DUST = 1e-9;
inline const std::vector<std::string> &private_cores() { static const std::vector<std::string> v{"personal"}; return v; }

inline int running_min(const std::string &book) {
  if(book == "virtual_tam") return 150;
  if(book == "virtual_fam") return 500;
  return 15;
}

struct Spec { std::string key, core, book, label; ostr model, kind, link, description; std::string status; };

// Rule based and AI traders side by side, as research (owner 12/09/2026, as on /options): the production rule based core's
// three books, then the one AI trader's. Each core shows under its code name (core.json "public_name", e.g. "mako"):
// the real core names stay private, and promoting another rule based core shows that core's code name.
inline std::vector<Spec> default_cores() {
  return {
    {"cip_rules", PRODUCTION_CORE, "cip", "CIP Rule Based Trader", std::string("CIP"), std::string("rules"), std::string("/crypto/cip/"),
     std::string("Fixed rules, no AI: trades the CIP top 10 coins with an entry, a stop and targets per coin, flat by 23:55 ET every night."), ""},
    {"tam_rules", PRODUCTION_CORE, "virtual_tam", "TAM Rule Based Trader", std::string("TAM"), std::string("rules"), std::string("/crypto/tam/"),
     std::string("Fixed rules, no AI: holds coins from the TAM swing list for days to weeks, with average-down levels, sell points and a stop."), ""},
    {"fam_rules", PRODUCTION_CORE, "virtual_fam", "FAM Rule Based Trader", std::string("FAM"), std::string("rules"), std::string("/crypto/fam/"),
     std::string("Fixed rules, no AI: holds coins from the FAM long-hold list for weeks to months, buying in the accumulation zone, with sell points and sell warnings."), ""},
    {"cip_ai", "claude_code_ai_trader", "cip", "CIP AI Trader", std::string("CIP"), std::string("ai"), std::string("/crypto/cip/"),
     std::string("The AI trader plans its own day trades from the CIP picks around the clock: up to 5 entries with a buy, a stop and a target, flat by 23:55 ET."), ""},
    {"tam_ai", "claude_code_ai_trader", "virtual_tam", "TAM AI Trader", std::string("TAM"), std::string("ai"), std::string("/crypto/tam/"),
     std::string("The AI trader holds coins from the TAM model for days to weeks, each with a stop and a target, reviewed every hour."), ""},
    {"fam_ai", "claude_code_ai_trader", "virtual_fam", "FAM AI Trader", std::string("FAM"), std::string("ai"), std::string("/crypto/fam/"),
     std::string("The AI trader holds coins from the FAM model for weeks, each with a stop and a target, reviewed every 4 hours."), ""},
  };
}

// ---- no AI model names in public (owner 12/08/2026: "on the OCA site we need to ensure the AI models are not named, from
// this point on only publicly publish one AI trader with a generic name") ----
// Every model or vendor name in a text becomes "AI" (then "AI AI" is folded); keys get the same in lower case. The site
// (websites php/ocacore_public_names.php) has its own guard too. Twin: site_export.py scrub_ai_text / scrub_ai_key.

inline std::string scrub_ai_text(const std::string &in) {
  static const std::regex names(
      "(^|[^A-Za-z])(claude[-_ ]?code[-_ ]?ai|claude[-_ ]?code|claude|anthropic|gemini|openai|chat ?gpt|"
      "gpt-?[0-9][a-z0-9.\\-]*|sonnet|opus|haiku|fable|llama|mistral|grok|deepseek)([-_ .]?[0-9][a-z0-9.\\-]*)?(?![A-Za-z])",
      std::regex::ECMAScript | std::regex::icase);
  static const std::regex twice("(^|[^A-Za-z])AI([ _-]+AI)+(?![A-Za-z])");
  return std::regex_replace(std::regex_replace(in, names, "$1AI"), twice, "$1AI");
}

inline std::string scrub_ai_key(const std::string &in) {
  std::string s = scrub_ai_text(in);
  for(auto &c : s) c = (char)tolower((unsigned char)c);
  static const std::regex twice("ai([_-]ai)+");
  return std::regex_replace(s, twice, "ai");
}

inline void scrub_ai_obj(Obj &o) {     // every string value (not the dict keys: those are the contract's names)
  if(o.kind == Obj::STR) o.s = scrub_ai_text(o.s);
  else if(o.kind == Obj::LIST) for(auto &x : o.list) scrub_ai_obj(x);
  else if(o.kind == Obj::DICT) for(auto &p : o.dict) scrub_ai_obj(p.second);
}

// ---- small helpers (site_export.py's) ----

inline std::optional<double> num(const oj &v) {     // a JSON number (not a bool), else none
  if(!v.is_number()) return std::nullopt;
  double x = v.get<double>();
  if(x != x) return std::nullopt;
  return x;
}
inline std::optional<double> num_at(const oj &o, const char *k) { return o.is_object() && o.contains(k) ? num(o[k]) : std::nullopt; }
inline ostr str_at(const oj &o, const char *k) { if(o.is_object() && o.contains(k) && o[k].is_string()) return o[k].get<std::string>(); return std::nullopt; }

inline std::optional<double> csv_num(const ostr &v) {     // float(v), none when it is not a number
  if(!v) return std::nullopt;
  std::string s = *v;
  while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
  if(s.empty()) return std::nullopt;
  char *end = nullptr;
  double x = std::strtod(s.c_str(), &end);
  if(!end || *end || x != x) return std::nullopt;
  return x;
}

inline std::string slurp(const std::string &p) {
  std::ifstream in(p, std::ios::binary);
  if(!in) return "";
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

inline oj read_json(const std::string &p) {
  std::error_code ec;
  if(!std::filesystem::is_regular_file(p, ec)) return oj();
  try { return oj::parse(slurp(p)); } catch(...) { return oj(); }
}

inline std::vector<oj> read_jsonl(const std::string &p) {
  std::vector<oj> out;
  std::string text = slurp(p), line;
  std::stringstream ss(text);
  while(std::getline(ss, line)) {
    if(!line.empty() && line.back() == '\r') line.pop_back();
    try { oj r = oj::parse(line); if(r.is_object()) out.push_back(r); } catch(...) {}
  }
  return out;
}

// csv.DictReader rows: {header: value}; a short row's missing fields are absent
inline std::vector<std::map<std::string, std::string>> read_csv(const std::string &p) {
  std::vector<std::map<std::string, std::string>> out;
  auto rows = scoreboard::csv_rows(slurp(p));
  if(rows.empty()) return out;
  for(size_t r = 1; r < rows.size(); r++) {
    std::map<std::string, std::string> m;
    for(size_t i = 0; i < rows[0].size() && i < rows[r].size(); i++) m[rows[0][i]] = rows[r][i];
    out.push_back(m);
  }
  return out;
}
inline ostr col(const std::map<std::string, std::string> &r, const char *k) { auto it = r.find(k); if(it == r.end()) return std::nullopt; return it->second; }
inline std::string strip(std::string s) {
  while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while(!s.empty() && isspace((unsigned char)s.front())) s.erase(0, 1);
  return s;
}

// UTF-8 code points of s (a stray byte is one)
inline std::vector<std::string> code_points(const std::string &s) {
  std::vector<std::string> out;
  for(size_t i = 0; i < s.size();) {
    unsigned char c = (unsigned char)s[i];
    size_t n = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
    if(i + n > s.size()) n = 1;
    out.push_back(s.substr(i, n));
    i += n;
  }
  return out;
}

// one line of public text, at most limit characters (cut at a space, with ...)
inline std::string text(const std::string &in, size_t limit = MAX_TEXT) {
  std::string s, w;
  auto ws = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; };
  for(char c : in) {
    if(ws(c)) { if(!w.empty()) { s += (s.empty() ? "" : " ") + w; w.clear(); } }
    else w += c;
  }
  if(!w.empty()) s += (s.empty() ? "" : " ") + w;
  auto cps = code_points(s);
  if(cps.size() <= limit) return s;
  std::vector<std::string> cut(cps.begin(), cps.begin() + (long)(limit - 3));
  long sp = -1;
  for(long i = (long)cut.size() - 1; i >= 0; i--) if(cut[i] == " ") { sp = i; break; }
  if(sp >= (long)(limit / 2)) cut.resize((size_t)sp);
  while(!cut.empty() && (cut.back() == " " || cut.back() == "," || cut.back() == ";" || cut.back() == ":" || cut.back() == ".")) cut.pop_back();
  std::string o;
  for(auto &x : cut) o += x;
  return o + "...";
}
inline std::string text(const ostr &s, size_t limit = MAX_TEXT) { return text(s ? *s : std::string(), limit); }

// '2026-12-04T15:59:25' (US Eastern; a space for the T is fine) -> Unix seconds
inline std::optional<int64_t> secs(const ostr &t) {
  if(!t || t->size() < 19) return std::nullopt;
  std::string s = t->substr(0, 19);
  if(s[10] == ' ') s[10] = 'T';
  int y, mo, d, h, mi, se;
  char tail;
  if(sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d%c", &y, &mo, &d, &h, &mi, &se, &tail) != 6) return std::nullopt;
  if(s[4] != '-' || s[7] != '-' || s[13] != ':' || s[16] != ':') return std::nullopt;
  if(mo < 1 || mo > 12 || d < 1 || h > 23 || mi > 59 || se > 61 || y < 1) return std::nullopt;
  static const int mdays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
  if(d > mdays[mo - 1] + (mo == 2 && leap ? 1 : 0)) return std::nullopt;
  return clock::et_to_utc(y, (unsigned)mo, (unsigned)d, h, mi, se);
}
inline Obj iso(const ostr &t) {      // the contract's ET time, or null
  if(!secs(t)) return Obj::none();
  std::string s = t->substr(0, 19);
  if(s[10] == ' ') s[10] = 'T';
  return Obj::str(s);
}

inline int64_t day_num(const std::string &d) {
  int y; unsigned m, dd;
  if(sscanf(d.c_str(), "%4d-%2u-%2u", &y, &m, &dd) != 3) return INT64_MIN;
  return clock::days_from_civil(y, m, dd);
}
inline std::string prev_day(const std::string &d) { return clock::day_string(day_num(d) - 1); }

inline std::vector<std::string> ledger_days(const std::string &folder) {
  std::vector<std::string> out;
  std::error_code ec;
  if(!std::filesystem::is_directory(folder, ec)) return out;
  for(auto &e : std::filesystem::directory_iterator(folder, ec)) {
    std::string n = e.path().filename().string();
    if(n.size() == 16 && n.compare(10, 6, ".jsonl") == 0 && n[4] == '-' && n[7] == '-') out.push_back(n.substr(0, 10));
  }
  std::sort(out.begin(), out.end());
  return out;
}

inline Obj m2(double v) { return Obj::number(py::round(v, 2) + 0.0); }       // dollars and percents, never -0.0
inline Obj r8(std::optional<double> v) { return v ? Obj::number(py::round(*v, 8) + 0.0) : Obj::none(); }
inline Obj opt_str(const ostr &s) { return s ? Obj::str(*s) : Obj::none(); }

// ---- the AI agent's decisions and cost ----

struct Decision { std::string time; std::vector<oj> items; };

inline std::vector<Decision> decisions(const std::string &root, std::vector<std::string> days, const std::string &point, const ostr &model) {
  std::vector<Decision> out;
  std::sort(days.begin(), days.end());
  days.erase(std::unique(days.begin(), days.end()), days.end());
  const char *key = point == "hold_plan" ? "holds" : "entries";
  for(auto &day : days) {
    std::string folder = root + "/agent/" + day;
    for(auto &r : read_jsonl(folder + "/decisions.jsonl")) {
      if(str_at(r, "point") != point || str_at(r, "status") != std::string("applied") || !str_at(r, "time")) continue;
      if(model && str_at(r, "model") != model) continue;
      bool have = false;
      oj items;
      ostr name = str_at(r, "decision");
      if(name && !name->empty() && name->find('/') == std::string::npos && (*name)[0] != '.') {
        oj d = read_json(folder + "/" + *name);
        if(d.is_object() && d.contains(key) && d[key].is_array()) { items = d[key]; have = true; }
      }
      if(!have) items = r.contains(key) && r[key].is_array() ? r[key] : oj::array();
      Decision x{*str_at(r, "time"), {}};
      for(auto &i : items) if(i.is_object() && str_at(i, "product")) x.items.push_back(i);
      out.push_back(x);
    }
  }
  std::stable_sort(out.begin(), out.end(), [](const Decision &a, const Decision &b) { return a.time < b.time; });
  return out;
}

inline std::optional<oj> plan_for(const std::vector<Decision> &decs, const std::string &product, const ostr &before) {
  std::optional<oj> best;
  for(auto &d : decs) {
    if(before && d.time.substr(0, 19) > before->substr(0, 19)) break;
    for(auto &x : d.items) if(*str_at(x, "product") == product) best = x;
  }
  return best;
}

// the AI cost of one book: hold_plan runs of its model for TAM / FAM, every other run (an unmatched hold_plan too) for CIP
inline double ai_cost(const std::string &root, const std::string &book) {
  std::string base = root + "/agent";
  std::error_code ec;
  if(!std::filesystem::is_directory(base, ec)) return 0.0;
  std::vector<std::string> names;
  for(auto &e : std::filesystem::directory_iterator(base, ec)) names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  ostr want;
  if(book.rfind("virtual_", 0) == 0) want = book.substr(8);
  double total = 0.0;
  for(auto &day : names) {
    std::string folder = base + "/" + day;
    if(day.size() != 10 || !std::filesystem::is_regular_file(folder + "/costs.jsonl", ec)) continue;
    std::map<std::string, std::string> models;
    for(auto &r : read_jsonl(folder + "/decisions.jsonl"))
      if(str_at(r, "point") == std::string("hold_plan") && str_at(r, "time") && str_at(r, "model")) models[*str_at(r, "time")] = *str_at(r, "model");
    for(auto &r : read_jsonl(folder + "/costs.jsonl")) {
      auto v = num_at(r, "cost_usd");
      if(!v) continue;
      ostr m;
      if(str_at(r, "point") == std::string("hold_plan")) {
        ostr t = str_at(r, "time");
        if(t && models.count(*t)) m = models[*t];
      }
      if(m == want) total += *v;
    }
  }
  return total;
}

// ---- the ledgers ----

struct Fill { std::string coid, product, side; double qty = 0, price = 0; ostr first, last; };

inline std::vector<Fill> fills(const std::vector<oj> &records) {
  struct Order { ostr product, side; };
  std::map<std::string, Order> orders;
  std::vector<Fill> out;
  std::map<std::string, size_t> at;
  for(auto &r : records) {
    ostr ev = str_at(r, "event");
    if(ev == std::string("placed") && r.contains("intent") && r["intent"].is_object()) {
      const oj &it = r["intent"];
      ostr coid = str_at(it, "client_order_id");
      if(coid) orders[*coid] = {str_at(it, "product"), str_at(it, "side")};
    } else if(ev == std::string("status") && str_at(r, "client_order_id")) {
      std::string coid = *str_at(r, "client_order_id");
      auto q = num_at(r, "filled_qty"), p = num_at(r, "filled_price");
      if(!q || *q == 0 || *q <= 0 || !p) continue;
      auto f = at.find(coid);
      if(f == at.end()) {
        Fill x;
        x.coid = coid;
        auto o = orders.find(coid);
        ostr prod = o != orders.end() ? o->second.product : str_at(r, "product"), side = o != orders.end() ? o->second.side : std::nullopt;
        x.product = prod ? *prod : std::string("\x01");
        x.side = side ? *side : std::string();
        x.price = *p; x.first = str_at(r, "time"); x.last = str_at(r, "time");
        at[coid] = out.size();
        out.push_back(x);
        f = at.find(coid);
      }
      Fill &x = out[f->second];
      if(*q > x.qty) x.last = str_at(r, "time");
      x.qty = *q; x.price = *p;
    }
  }
  return out;
}

inline std::optional<double> last_price(const oj &acct, const std::string &product) {
  if(!acct.contains("last") || !acct["last"].is_object() || !acct["last"].contains(product)) return std::nullopt;
  auto p = num_at(acct["last"][product], "price");
  if(p && *p > 0) return p;
  return std::nullopt;
}

inline std::vector<std::pair<std::string, double>> held(const oj &acct) {
  std::map<std::string, double> m;
  if(acct.contains("positions") && acct["positions"].is_object())
    for(auto it = acct["positions"].begin(); it != acct["positions"].end(); ++it) {
      auto q = num(it.value());
      if(q && std::fabs(*q) >= DUST) m[it.key()] = *q;
    }
  return std::vector<std::pair<std::string, double>>(m.begin(), m.end());
}

inline bool running_now(const std::string &folder, const std::string &book, int64_t now) {
  auto days = ledger_days(folder);
  if(days.empty()) return false;
  auto recs = read_jsonl(folder + "/" + days.back() + ".jsonl");
  if(recs.empty()) return false;
  auto t = secs(str_at(recs.back(), "time"));
  return t && now - *t <= 60 * running_min(book);
}

inline double drawdown(double start, const std::vector<double> &values) {
  double peak = start, worst = 0.0;
  for(double v : values) { peak = std::max(peak, v); worst = std::max(worst, peak - v); }
  return worst;
}

inline std::string exit_text(const ostr &exits) {
  std::vector<std::string> out;
  std::string s = exits ? *exits : "", part;
  std::stringstream ss(s);
  while(std::getline(ss, part, ',')) {
    std::string p = strip(part);
    if(p.empty()) continue;
    bool digits = p.size() > 1 && std::all_of(p.begin() + 1, p.end(), [](char c) { return c >= '0' && c <= '9'; });
    std::string w = p == "flatten" ? "23:55 flatten" : p[0] == 'T' && digits ? "target " + p.substr(1) : p;
    if(std::find(out.begin(), out.end(), w) == out.end()) out.push_back(w);
  }
  std::string o;
  for(auto &w : out) o += (o.empty() ? "" : ", ") + w;
  return o;
}

inline std::string lower(std::string s) { for(auto &c : s) c = (char)tolower((unsigned char)c); return s; }
inline std::string fmt_num(double v) {        // Python's str(int(v)) for a whole number, else repr
  if(v == std::floor(v) && std::fabs(v) < 1e15) { char b[32]; snprintf(b, sizeof(b), "%lld", (long long)v); return b; }
  return py::repr(v);
}

inline std::string entry_reason(const std::vector<oj> &records, const std::string &product, const ostr &before) {
  const oj *best = nullptr;
  for(auto &r : records)
    if(str_at(r, "event") == std::string("entry_mode") && str_at(r, "product") == product && str_at(r, "time"))
      if(!before || str_at(r, "time")->substr(0, 19) <= before->substr(0, 19)) best = &r;
  if(!best) return "";
  oj reads = best->contains("reads") && (*best)["reads"].is_object() ? (*best)["reads"] : oj::object();
  std::vector<std::string> parts;
  ostr es = str_at(reads, "Entry_Style");
  if(es && !es->empty()) parts.push_back("CIP " + lower(*es) + " entry");
  auto sc = num_at(reads, "Day_Trade_Score");
  if(sc) parts.push_back("day trade score " + fmt_num(*sc));
  static const std::pair<const char *, const char *> ks[] = {{"Daily_Trend", "daily trend"}, {"Intraday_Trend", "intraday trend"}, {"Collapse_Risk", "collapse risk"}};
  for(auto &k : ks) { ostr v = str_at(reads, k.first); if(v && !v->empty()) parts.push_back(std::string(k.second) + " " + lower(*v)); }
  std::string o;
  for(auto &p : parts) o += (o.empty() ? "" : ", ") + p;
  return o;
}

inline void entry_levels(const std::vector<oj> &records, const std::string &product, std::optional<double> &stop, std::vector<double> &targets) {
  stop.reset(); targets.clear();
  for(auto &r : records) {
    if(str_at(r, "product") != product) continue;
    if(str_at(r, "event") == std::string("entry_mode") && r.contains("levels") && r["levels"].is_object()) {
      const oj &lv = r["levels"];
      stop = num_at(lv, "Stop_Exit");
      targets.clear();
      for(const char *k : {"Sell_Target_1", "Sell_Target_2", "Sell_Target_3", "Sell_Target_4"}) {
        auto v = num_at(lv, k);
        if(v && std::find(targets.begin(), targets.end(), *v) == targets.end()) targets.push_back(*v);
      }
    } else if(str_at(r, "event") == std::string("stop_moved") && num_at(r, "stop_price")) stop = num_at(r, "stop_price");
  }
}

// ---- one core ----

struct DayPoint { double equity = 0, pnl = 0; long long trades = 0; };

inline Obj score(double start, double equity, double unrealized, const std::vector<Obj> &closed, long long entries, double fees,
                 const std::vector<double> &day_values, std::optional<double> cost) {
  long long wins = 0;
  for(auto &t : closed) if(t.get("pnl")->num() > 0) wins++;
  long long n = (long long)closed.size();
  double pnl = equity - start, prev = day_values.empty() ? start : day_values.back();
  std::vector<double> vals = day_values;
  vals.push_back(equity);
  Obj s = Obj::new_dict();
  s.set("equity", m2(equity)); s.set("pnl", m2(pnl)); s.set("realized", m2(pnl - unrealized)); s.set("unrealized", m2(unrealized));
  s.set("today_pnl", m2(equity - prev));
  s.set("win_rate", n ? Obj::number(py::round(100.0 * (double)wins / (double)n, 1) + 0.0) : Obj::none());
  s.set("wins", Obj::integer(wins)); s.set("losses", Obj::integer(n - wins)); s.set("closes", Obj::integer(n));
  s.set("entries", Obj::integer(entries)); s.set("max_drawdown", m2(drawdown(start, vals))); s.set("fees", m2(fees));
  if(cost) { s.set("ai_cost", m2(*cost)); s.set("net_after_ai", m2(pnl - *cost)); }
  return s;
}

inline Obj fill_days(const std::map<std::string, DayPoint> &points, const std::string &today, std::vector<double> &values) {
  std::vector<Obj> out;
  values.clear();
  if(!points.empty()) {
    int64_t first = day_num(points.begin()->first), last = day_num(today) - 1;
    std::optional<double> prev;
    for(int64_t d = first; d <= last; d++) {
      std::string ds = clock::day_string(d);
      auto it = points.find(ds);
      DayPoint p;
      if(it == points.end()) { if(!prev) continue; p.equity = *prev; }
      else p = it->second;
      prev = p.equity;
      Obj o = Obj::new_dict();
      o.set("date", Obj::str(ds)); o.set("equity", m2(p.equity)); o.set("pnl", m2(p.pnl)); o.set("trades", Obj::integer(p.trades));
      out.push_back(o);
    }
  }
  if(out.size() > MAX_DAYS) out.erase(out.begin(), out.end() - (long)MAX_DAYS);
  Obj l = Obj::new_list();
  for(auto &o : out) { l.push(o); values.push_back(o.get("equity")->num()); }
  return l;
}

inline Obj core_obj(const Spec &spec, const std::string &mode, const oj &acct, double start, bool running, const Obj &sc,
                    const Obj &days, const Obj &positions, const std::vector<Obj> &closed) {
  std::string status = !spec.status.empty() ? spec.status : running ? "active" : "idle";
  Obj c = Obj::new_dict();
  c.set("key", Obj::str(spec.key)); c.set("label", Obj::str(text(spec.label, 60))); c.set("model", opt_str(spec.model)); c.set("kind", opt_str(spec.kind));
  c.set("mode", Obj::str(mode == "virtual" || mode == "paper" || mode == "live" ? mode : "virtual")); c.set("status", Obj::str(status));
  c.set("running", Obj::boolean(running && status == "active")); c.set("description", Obj::str(text(spec.description)));
  c.set("currency", Obj::str("USD")); c.set("starting_cash", m2(start)); c.set("started", iso(str_at(acct, "created")));
  c.set("link", Obj::str(spec.link && !spec.link->empty() ? *spec.link : "/crypto/"));
  c.set("score", sc); c.set("days", days); c.set("positions", positions);
  Obj t = Obj::new_list();
  for(size_t i = closed.size() > MAX_TRADES ? closed.size() - MAX_TRADES : 0; i < closed.size(); i++) t.push(closed[i]);
  c.set("trades", t);
  return c;
}

using CostFn = std::function<double(const std::string &, const std::string &)>;

inline std::optional<Obj> cip_core(const std::string &root, const Spec &spec, int64_t now, const std::string &today, const CostFn &cost_on) {
  std::string rep = root + "/screeners/cip/trader";
  oj head = read_json(rep + "/cip_trader.json");
  std::string mode = str_at(head, "mode") ? *str_at(head, "mode") : "virtual";
  std::string folder = root + "/trading/coinbase/" + mode;
  oj acct = read_json(folder + "/account.json");
  if(!acct.is_object()) return std::nullopt;
  double start = num_at(acct, "start_cash").value_or(0.0), cash = num_at(acct, "cash").value_or(0.0);
  if(start == 0) start = 0.0;
  if(cash == 0) cash = 0.0;
  bool ai = spec.kind == std::string("ai");
  std::map<std::string, std::vector<Decision>> dcache;
  auto decs = [&](const std::string &d) -> const std::vector<Decision> & {
    auto it = dcache.find(d);
    if(it == dcache.end()) it = dcache.emplace(d, decisions(root, {prev_day(d), d}, "trade_plan", std::nullopt)).first;
    return it->second;
  };

  std::map<std::string, DayPoint> points;
  for(auto &r : read_csv(rep + "/cip_trader_days.csv")) {
    std::string d = strip(col(r, "Day").value_or(""));
    auto cum = csv_num(col(r, "Cumulative"));
    if(d.size() != 10 || d >= today || !cum) continue;
    auto nt = csv_num(col(r, "Net")), tr = csv_num(col(r, "Trades"));
    points[d] = {start + *cum, nt && *nt != 0 ? *nt : 0.0, (long long)(tr && *tr != 0 ? *tr : 0.0)};
  }
  std::vector<double> dvals;
  Obj days = fill_days(points, today, dvals);

  std::map<std::string, std::pair<std::vector<oj>, std::vector<Fill>>> ledgers;
  std::vector<Obj> closed;
  double fees = 0.0;
  long long entries = 0;
  for(auto &r : read_csv(rep + "/cip_trader_trades.csv")) {
    std::string d = strip(col(r, "Day").value_or("")), product = strip(col(r, "Product").value_or(""));
    if(d.size() != 10 || product.empty()) continue;
    entries++;
    auto fe = csv_num(col(r, "Fees"));
    fees += fe && *fe != 0 ? *fe : 0.0;
    if(col(r, "Result").value_or("") == "Open") continue;
    if(!ledgers.count(d)) { auto recs = read_jsonl(folder + "/" + d + ".jsonl"); ledgers[d] = {recs, fills(recs)}; }
    auto &lg = ledgers[d];
    ostr opened, closed_at;
    double qty = 0.0;
    for(auto &f : lg.second) {
      if(f.product != product) continue;
      if(f.side == "BUY") { qty += f.qty; if(f.first && (!opened || *f.first < *opened)) opened = f.first; }
      else if(f.side == "SELL") { if(f.last && (!closed_at || *f.last > *closed_at)) closed_at = f.last; }
    }
    std::string reason;
    if(ai) { auto p = plan_for(decs(d), product, opened); if(p && str_at(*p, "reason")) reason = *str_at(*p, "reason"); }
    if(reason.empty()) reason = entry_reason(lg.first, product, opened);
    auto net = csv_num(col(r, "Net")), pct = csv_num(col(r, "Net_Pct"));
    Obj t = Obj::new_dict();
    t.set("symbol", Obj::str(product)); t.set("side", Obj::str("long")); t.set("qty", r8(qty));
    t.set("entry", r8(csv_num(col(r, "Avg_Buy")))); t.set("exit", r8(csv_num(col(r, "Avg_Sell"))));
    t.set("opened", opened ? iso(opened) : Obj::none()); t.set("closed", closed_at ? iso(closed_at) : Obj::none());
    t.set("pnl", m2(net && *net != 0 ? *net : 0.0)); t.set("pnl_pct", pct ? m2(100.0 * *pct) : Obj::none());
    t.set("reason", Obj::str(text(reason))); t.set("exit_reason", Obj::str(exit_text(col(r, "Exits"))));
    closed.push_back(t);
  }

  auto recs = read_jsonl(folder + "/" + today + ".jsonl");
  auto fl = fills(recs);
  Obj positions = Obj::new_list();
  double marked = 0.0, unreal = 0.0;
  for(auto &h : held(acct)) {
    const std::string &product = h.first;
    double q = h.second, bq = 0.0, bc = 0.0;
    ostr opened;
    for(auto &f : fl) if(f.product == product && f.side == "BUY") { bq += f.qty; if(f.first && (!opened || *f.first < *opened)) opened = f.first; }
    for(auto &f : fl) if(f.product == product && f.side == "BUY") bc += f.qty * f.price;
    std::optional<double> mark = last_price(acct, product), entry = bq > 0 ? std::optional<double>(bc / bq) : mark;
    if(!mark) mark = entry;
    if(!mark) continue;
    marked += q * *mark;
    double u = q * (*mark - *entry);
    unreal += u;
    std::optional<double> stop;
    std::vector<double> targets;
    entry_levels(recs, product, stop, targets);
    if(ai) {
      auto p = plan_for(decs(today), product, std::nullopt);
      if(p) {
        if(num_at(*p, "stop")) stop = num_at(*p, "stop");
        if(num_at(*p, "target")) targets = {*num_at(*p, "target")};
      }
    }
    Obj x = Obj::new_dict(), tg = Obj::new_list();
    for(size_t i = 0; i < targets.size() && i < 5; i++) tg.push(r8(targets[i]));
    x.set("symbol", Obj::str(product)); x.set("side", Obj::str("long")); x.set("qty", r8(q)); x.set("entry", r8(entry)); x.set("mark", r8(mark));
    x.set("stop", r8(stop)); x.set("targets", tg); x.set("unrealized", m2(u));
    x.set("unrealized_pct", *entry != 0 ? m2(100.0 * (*mark / *entry - 1)) : Obj::none());
    x.set("opened", opened ? iso(opened) : Obj::none());
    positions.push(x);
  }
  double equity = cash + marked;
  std::optional<double> cost;
  if(ai) cost = cost_on(root, "cip");
  return core_obj(spec, mode, acct, start, running_now(folder, mode, now), score(start, equity, unreal, closed, entries, fees, dvals, cost),
                  days, positions, closed);
}

inline std::optional<Obj> hold_core(const std::string &root, const Spec &spec, int64_t now, const std::string &today, const CostFn &cost_on) {
  const std::string &book = spec.book;
  std::string model = book.substr(8), folder = root + "/trading/coinbase/" + book;
  oj acct = read_json(folder + "/account.json");
  if(!acct.is_object()) return std::nullopt;
  double start = num_at(acct, "start_cash").value_or(0.0), cash = num_at(acct, "cash").value_or(0.0);
  bool ai = spec.kind == std::string("ai");
  oj plans = read_json(folder + "/hold_book.json");
  if(!plans.is_object()) plans = oj::object();

  std::map<std::string, DayPoint> points;
  std::map<std::string, std::string> exit_why;
  auto ldays = ledger_days(folder);
  for(auto &d : ldays) {
    auto recs = read_jsonl(folder + "/" + d + ".jsonl");
    long long n = 0;
    for(auto &r : recs) {
      ostr ev = str_at(r, "event");
      if(ev == std::string("placed")) {
        oj it = r.contains("intent") && r["intent"].is_object() ? r["intent"] : oj::object();
        if(str_at(it, "side") == std::string("SELL") && str_at(r, "plan")) exit_why[*str_at(r, "plan")] = str_at(r, "why").value_or("");
        n++;
      }
      if(d < today && ev == std::string("hold_ok")) {
        auto c = num_at(r, "cash"), v = num_at(r, "value");
        if(c && v) points[d] = {*c + *v, 0.0, 0};
      }
    }
    if(points.count(d)) points[d].trades = n;
  }
  double prev = start;
  for(auto &kv : points) { kv.second.pnl = kv.second.equity - prev; prev = kv.second.equity; }
  std::vector<double> dvals;
  Obj days = fill_days(points, today, dvals);

  std::vector<Decision> decs;
  if(ai) {
    std::vector<std::string> dd;
    if(!ldays.empty()) dd.assign(ldays.size() > 3 ? ldays.end() - 3 : ldays.begin(), ldays.end());
    dd.push_back(today);
    decs = decisions(root, dd, "hold_plan", model);
  }
  std::vector<std::pair<std::string, std::string>> order;     // (opened, key)
  for(auto it = plans.begin(); it != plans.end(); ++it) {
    const oj &p = it.value();
    std::string o;
    if(p.is_object() && p.contains("opened")) o = p["opened"].is_string() ? p["opened"].get<std::string>() : p["opened"].is_null() ? "" : p["opened"].dump();
    order.push_back({o, it.key()});
  }
  std::sort(order.begin(), order.end());
  std::vector<Obj> closed;
  Obj positions = Obj::new_list();
  std::set<std::string> listed;
  double fees = 0.0, marked = 0.0, unreal = 0.0;
  long long entries = 0;
  for(auto &ok : order) {
    const oj &p = plans[ok.second];
    if(!p.is_object() || !str_at(p, "product")) continue;
    double bought = num_at(p, "bought").value_or(0.0), cost = num_at(p, "cost").value_or(0.0);
    if(bought <= 0) continue;
    entries++;
    double pfees = num_at(p, "fees").value_or(0.0);
    fees += pfees;
    double avg = cost / bought;
    std::string product = *str_at(p, "product");
    ostr opened = str_at(p, "opened");
    std::string reason;
    if(ai && opened && opened->size() >= 10 && day_num(opened->substr(0, 10)) != INT64_MIN) {
      std::string od = opened->substr(0, 10);
      auto x = plan_for(decisions(root, {prev_day(od), od}, "hold_plan", model), product, opened);
      if(x && str_at(*x, "reason")) reason = *str_at(*x, "reason");
    }
    bool is_closed = p.contains("closed") && !p["closed"].is_null() && !(p["closed"].is_string() && p["closed"].get<std::string>().empty()) &&
                     !(p["closed"].is_boolean() && !p["closed"].get<bool>());
    if(is_closed) {
      double sold = num_at(p, "sold").value_or(0.0), proceeds = num_at(p, "proceeds").value_or(0.0);
      double pnl = proceeds - cost - pfees;
      auto w = exit_why.find(ok.second);
      Obj t = Obj::new_dict();
      t.set("symbol", Obj::str(product)); t.set("side", Obj::str("long")); t.set("qty", r8(bought)); t.set("entry", r8(avg));
      t.set("exit", sold > 0 ? r8(proceeds / sold) : Obj::none()); t.set("opened", iso(opened)); t.set("closed", iso(str_at(p, "closed")));
      t.set("pnl", m2(pnl)); t.set("pnl_pct", cost != 0 ? m2(100.0 * pnl / cost) : Obj::none());
      t.set("reason", Obj::str(text(reason))); t.set("exit_reason", Obj::str(text(w != exit_why.end() && !w->second.empty() ? w->second : "plan closed", 80)));
      closed.push_back(t);
      continue;
    }
    double q = num_at(p, "held").value_or(0.0);
    if(q < DUST) continue;
    double mark = last_price(acct, product).value_or(avg);
    marked += q * mark;
    double u = q * (mark - avg);
    unreal += u;
    std::optional<double> stop, target;
    if(ai) { auto x = plan_for(decs, product, std::nullopt); if(x) { stop = num_at(*x, "stop"); target = num_at(*x, "target"); } }
    Obj x = Obj::new_dict(), tg = Obj::new_list();
    if(target) tg.push(r8(target));
    x.set("symbol", Obj::str(product)); x.set("side", Obj::str("long")); x.set("qty", r8(q)); x.set("entry", r8(avg)); x.set("mark", r8(mark));
    x.set("stop", r8(stop)); x.set("targets", tg); x.set("unrealized", m2(u));
    x.set("unrealized_pct", avg != 0 ? m2(100.0 * (mark / avg - 1)) : Obj::none()); x.set("opened", iso(opened));
    positions.push(x);
    listed.insert(product);
  }
  for(auto &h : held(acct)) if(!listed.count(h.first)) marked += h.second * last_price(acct, h.first).value_or(0.0);
  std::stable_sort(closed.begin(), closed.end(), [](const Obj &a, const Obj &b) {
    std::string ca = a.get("closed")->text(), cb = b.get("closed")->text();
    if(ca != cb) return ca < cb;
    return a.get("symbol")->s < b.get("symbol")->s;
  });
  double equity = cash + marked;
  std::optional<double> cost;
  if(ai) cost = cost_on(root, book);
  return core_obj(spec, "virtual", acct, start, running_now(folder, book, now), score(start, equity, unreal, closed, entries, fees, dvals, cost),
                  days, positions, closed);
}

// ---- the file ----

// A core's public code name: core.json "public_name", 1-24 letters, digits, spaces, "_" or "-", starting with a letter or
// digit. Never a core's real name (no code name is published then). Twin: site_export.py code_name.
inline std::string code_name(const std::string &main, const std::string &name, const json &reg) {
  json m;
  try { m = manifest(main, name, reg); } catch(const CoreError &) { return ""; }
  if(!m.contains("public_name") || !m["public_name"].is_string()) return "";
  std::string v = m["public_name"].get<std::string>();
  const char *ws = " \t\n\r\f\v";
  size_t b = v.find_first_not_of(ws);
  if(b == std::string::npos) return "";
  v = v.substr(b, v.find_last_not_of(ws) - b + 1);
  static const std::regex ok("^[A-Za-z0-9][A-Za-z0-9 _-]{0,23}$");
  if(!std::regex_match(v, ok)) return "";
  auto low = [](std::string x) { for(auto &c : x) c = (char)tolower((unsigned char)c); return x; };
  std::string lv = low(v);
  for(auto &n : core_names(reg)) if(low(n) == lv) return "";
  for(auto &n : private_cores()) if(low(n) == lv) return "";
  return v;
}

inline std::vector<Spec> core_list(const std::string &main) {
  oj d = read_json(main + "/etc/ocacore_site.json");
  if(!(d.is_object() && d.contains("cores") && d["cores"].is_array())) return default_cores();
  std::vector<Spec> out;
  for(auto &x : d["cores"]) {
    if(!x.is_object()) continue;
    bool ok = true;
    for(const char *k : {"key", "core", "book", "label"}) { ostr v = str_at(x, k); if(!v || v->empty()) ok = false; }
    if(!ok) continue;
    out.push_back({*str_at(x, "key"), *str_at(x, "core"), *str_at(x, "book"), *str_at(x, "label"), str_at(x, "model"), str_at(x, "kind"),
                   str_at(x, "link"), str_at(x, "description"), ""});
  }
  return out;
}

inline Obj build(const std::string &main, int64_t now) {
  json reg = load_registry(main);
  std::string prod = production(reg), today = clock::to_et(now).date();
  std::map<std::pair<std::string, std::string>, double> cache;
  CostFn cost_on = [&](const std::string &root, const std::string &book) {
    auto k = std::make_pair(root, book);
    auto it = cache.find(k);
    if(it == cache.end()) it = cache.emplace(k, ai_cost(root, book)).first;
    return it->second;
  };
  Obj cores = Obj::new_list();
  std::set<std::string> seen;
  auto names = core_names(reg);
  std::string ai_core;     // only one AI core is published (owner 12/08): the first AI entry's
  for(Spec spec : core_list(main)) {
    std::string name = spec.core == PRODUCTION_CORE ? prod : spec.core;
    spec.key = scrub_ai_key(spec.key);
    bool key_ok = std::all_of(spec.key.begin(), spec.key.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'; });
    // a private core shows only when promoted to production and under its code name (owner 12/09/2026: "if we move personal
    // to the prod rule based core tshark will appear on the website")
    bool known = std::find(names.begin(), names.end(), name) != names.end();
    bool priv = std::find(private_cores().begin(), private_cores().end(), name) != private_cores().end() &&
                !(spec.core == PRODUCTION_CORE && known && !code_name(main, name, reg).empty());
    if(priv || !known || seen.count(spec.key) || cores.list.size() >= MAX_CORES || !key_ok)
      continue;
    if(spec.kind == std::string("ai")) {
      if(ai_core.empty()) ai_core = name;
      else if(name != ai_core) continue;
    }
    std::string root = core_root(main, name, reg);
    if(spec.kind == std::string("ai")) {
      json ag = json::object();
      try { json m = manifest(main, name, reg); if(m.contains("agent") && m["agent"].is_object()) ag = m["agent"]; } catch(const CoreError &) {}
      std::error_code ec;
      if(std::filesystem::exists(root + "/agent/KILL", ec)) spec.status = "stopped";
      else if(!(ag.contains("enabled") && ag["enabled"].is_boolean() && ag["enabled"].get<bool>())) spec.status = "paused";
    }
    std::optional<Obj> c;
    if(spec.book == "cip") c = cip_core(root, spec, now, today, cost_on);
    else if(spec.book == "virtual_tam" || spec.book == "virtual_fam") c = hold_core(root, spec, now, today, cost_on);
    if(c) {
      std::string cn = code_name(main, name, reg);
      if(!cn.empty()) c->set("code_name", Obj::str(cn));
      scrub_ai_obj(*c); seen.insert(spec.key); cores.push(*c);
    }
  }
  char g[32];
  time_t tt = (time_t)now;
  struct tm u;
  gmtime_r(&tt, &u);
  strftime(g, sizeof(g), "%Y-%m-%dT%H:%M:%SZ", &u);
  Obj doc = Obj::new_dict();
  doc.set("schema", Obj::str(SCHEMA)); doc.set("project", Obj::str("oca")); doc.set("generated_utc", Obj::str(g));
  doc.set("generated_epoch", Obj::integer(now)); doc.set("cores", cores);
  return doc;
}

inline std::string write(const std::string &main, const Obj &doc, const std::string &out = "") {
  std::string p = out.empty() ? main + "/ocacore/oca_cores.json" : out;
  std::filesystem::create_directories(std::filesystem::path(p).parent_path());
  { std::ofstream f(p + ".tmp", std::ios::binary); f << doc.dumps(1) << "\n"; }
  std::filesystem::rename(p + ".tmp", p);
  return p;
}

inline std::string summary(const Obj &doc) {
  std::string parts;
  const Obj *cs = doc.get("cores");
  for(auto &c : cs->list) {
    const Obj *s = c.get("score");
    parts += (parts.empty() ? "" : "; ") + c.get("key")->s + " " + c.get("mode")->s + " equity " + py::f(s->get("equity")->num(), 2) + " pnl " +
             py::f(s->get("pnl")->num(), 2) + ", " + std::to_string(s->get("closes")->i) + " closed, " + std::to_string(c.get("positions")->list.size()) + " open" +
             (s->get("net_after_ai") ? ", net after AI " + py::f(s->get("net_after_ai")->num(), 2) : "");
  }
  return "ocacore site export: " + std::to_string(cs->list.size()) + " cores (" + parts + ")";
}

}  // namespace site
}  // namespace cores
}  // namespace oca

#endif  // __OCA_CORES_SITE_EXPORT_H__
