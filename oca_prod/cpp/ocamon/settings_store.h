// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/20/2026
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
// settings_store.h: load, check, save and restore the settings files the settings window edits (oca_public
// oca_trader/settings_store.py and oca_common/settings_files.py's twin: the same files, checks and records).
//
//   trade    trading/trade_settings.json (the trader reads it every cycle)
//   model    etc/oca_cip.json, oca_tam.json, oca_fam.json (read at the start of every run)
//   manager  etc/oca_cip_manager.json, oca_news_manager.json, oca_hold_manager/<model>.json,
//            oca_trader_manager.json (virtual) and oca_trader_manager/<api>/<mode>.json (each manager reloads it)
//
// Every file holds overrides only (a key equal to its default is left out). A save, under the store lock: a note is
// needed; refused when the file changed on disk since it was loaded or the new values fail the checks; the old file
// is copied to <store>/backups/<file>.<stamp>.json; the new file is written atomically; one record goes to
// <store>/changes.jsonl ({time, actor, note, file, changes, before, after}). The store is <root>/db/settings.
// The catalog (keys, kinds, defaults, help) is oca_public's (settings_catalog_json.h, make_catalog_header.py).
// Header only (no wx).
// ----------------------------------------------------------- //
#ifndef __OCAMON_SETTINGS_STORE_H__
#define __OCAMON_SETTINGS_STORE_H__

#include <fcntl.h>
#include <pwd.h>
#include <sys/file.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "manager.h"
#include "model_settings.h"
#include "nlohmann/json.hpp"
#include "pyobj.h"
#include "settings_catalog_json.h"
namespace oca { namespace trader { using py::Obj; } }      // trade_settings.h expects it (ledger.h / broker.h bring it)
#include "trade_settings.h"

namespace ocamon {
namespace store {

namespace fs = std::filesystem;
using json = nlohmann::json;
using ojson = nlohmann::ordered_json;

struct SaveError : std::runtime_error { explicit SaveError(const std::string &m) : std::runtime_error(m) {} };
struct StaleError : SaveError { explicit StaleError(const std::string &m) : SaveError(m) {} };

struct Setting {
  std::string key, group, kind, help;   // kind: float, int, bool, str, time, choice, symbols, list, json
  json def;
  bool risk = false, live_only = false;
};

struct Spec {
  std::string file, title, kind, name;   // kind: trade | model | manager; file: under etc/ (trade: trade_settings.json)
  std::vector<Setting> settings;
  const Setting *find(const std::string &k) const {
    for(auto &s : settings) if(s.key == k) return &s;
    return nullptr;
  }
};

struct Catalog {
  std::vector<Spec> specs;              // trade first, then the files in oca_public's order
  std::map<std::string, std::vector<std::string>> choices;
  std::vector<std::string> manager_jobs;
  const Spec *find(const std::string &file) const {
    for(auto &s : specs) if(s.file == file) return &s;
    return nullptr;
  }
};

inline const Catalog &catalog() {
  static Catalog c = [] {
    Catalog out;
    json d = json::parse(SETTINGS_CATALOG_JSON);
    Spec t;
    t.file = "trade_settings.json"; t.title = "Trader"; t.kind = "trade"; t.name = "trade_settings";
    for(auto &x : d["trade"]) {
      Setting s;
      s.key = x["key"]; s.group = x["group"]; s.kind = x["kind"]; s.help = x["help"]; s.def = x["default"];
      s.risk = x.value("risk", false); s.live_only = x.value("live_only", false);
      t.settings.push_back(s);
    }
    out.specs.push_back(t);
    for(auto &f : d["files"]) {
      Spec sp;
      sp.file = f["file"]; sp.title = f["title"]; sp.kind = f["kind"]; sp.name = f["name"];
      for(auto &x : f["settings"]) {
        Setting s;
        s.key = x["key"]; s.group = x["group"]; s.kind = x["kind"]; s.help = x["help"]; s.def = x["default"];
        sp.settings.push_back(s);
      }
      out.specs.push_back(sp);
    }
    for(auto &kv : d["trade_choices"].items()) out.choices[kv.key()] = kv.value().get<std::vector<std::string>>();
    for(auto &kv : d["choices"].items()) out.choices[kv.key()] = kv.value().get<std::vector<std::string>>();
    out.manager_jobs = d["manager_jobs"].get<std::vector<std::string>>();
    return out;
  }();
  return c;
}

inline std::string sha_of(const std::string *text) {      // a change stamp (not cryptographic): size + FNV-1a
  if(!text) return "none";
  unsigned long long h = 1469598103934665603ULL;
  for(unsigned char ch : *text) { h ^= ch; h *= 1099511628211ULL; }
  char b[48];
  snprintf(b, sizeof(b), "%zu-%016llx", text->size(), h);
  return b;
}

inline bool hhmm_ok(const json &v) {
  if(!v.is_string()) return false;
  static const std::regex re("([01][0-9]|2[0-3]):[0-5][0-9]");
  return std::regex_match(v.get<std::string>(), re);
}
inline int minutes(const json &v) { std::string s = v.get<std::string>(); return std::stoi(s.substr(0, 2)) * 60 + std::stoi(s.substr(3, 2)); }

struct Loaded {
  json overrides = json::object();
  bool exists = false;
  std::string text, digest = "none";
};

class Store {
 public:
  const Spec *spec;
  std::string path, root, data_root;

  Store(const Spec &sp, const std::string &data) : spec(&sp), data_root(data) {
    path = sp.kind == "trade" ? data + "/trading/trade_settings.json" : data + "/etc/" + sp.file;
    root = data + "/db/settings";
  }

  Loaded read() const {
    Loaded l;
    std::ifstream in(path);
    if(!in) return l;
    std::stringstream ss;
    ss << in.rdbuf();
    l.exists = true;
    l.text = ss.str();
    l.digest = sha_of(&l.text);
    try {
      json d = l.text.find_first_not_of(" \t\r\n") == std::string::npos ? json::object() : json::parse(l.text);
      if(d.is_object()) l.overrides = d;
    } catch(...) {}
    if(spec->kind == "trade" && l.overrides.contains("paper_cash") && !l.overrides.contains("virtual_cash")) {
      l.overrides["virtual_cash"] = l.overrides["paper_cash"];
      l.overrides.erase("paper_cash");
    }
    return l;
  }

  json defaults() const {
    json d = json::object();
    for(auto &s : spec->settings) d[s.key] = s.def;
    if(spec->kind == "manager" && spec->name == "oca_trader_manager" && spec->file.find('/') != std::string::npos) {
      std::string f = spec->file.substr(spec->file.rfind('/') + 1);
      d["mode"] = f.substr(0, f.size() - 5);            // each unit's own mode by default
    }
    return d;
  }

  json effective(const json &overrides) const {
    json e = defaults();
    if(overrides.is_object()) for(auto &kv : overrides.items()) e[kv.key()] = kv.value();
    return e;
  }

  // only the keys that differ from the defaults, in catalog order
  ojson compact(const json &values) const {
    json d = defaults();
    ojson out = ojson::object();
    for(auto &s : spec->settings)
      if(values.contains(s.key) && values[s.key] != d[s.key]) out[s.key] = ojson::parse(values[s.key].dump());
    return out;
  }

  std::vector<std::string> check(const json &overrides, bool confirm_block = false) const {
    if(!overrides.is_object()) return {"the file must hold a JSON object"};
    if(spec->kind == "trade") return check_trade(overrides, confirm_block);
    if(spec->kind == "model") return check_model(overrides);
    return check_manager(overrides);
  }

  // save: values = any set of keys (defaults are dropped). Returns the change record.
  json save(const json &values, const Loaded &loaded, const std::string &note, const std::string &actor = "",
            bool confirm_block = false) const {
    std::string n = note;
    n.erase(0, n.find_first_not_of(" \t\r\n"));
    while(!n.empty() && isspace((unsigned char)n.back())) n.pop_back();
    if(n.empty()) throw SaveError("a note is needed: say why the settings change");
    ojson fresh = compact(effective(values));
    json fresh_j = json::parse(fresh.dump());
    auto problems = check(fresh_j, confirm_block);
    if(!problems.empty()) {
      std::string m;
      for(auto &p : problems) m += (m.empty() ? "" : "; ") + p;
      throw SaveError(m);
    }
    fs::create_directories(root);
    int fd = ::open((root + "/.lock").c_str(), O_CREAT | O_WRONLY, 0644);
    if(fd < 0) throw SaveError("cannot open the settings store lock in " + root);
    ::flock(fd, LOCK_EX);
    try {
      Loaded cur = read();
      if(cur.digest != loaded.digest) throw StaleError(spec->file + " changed on disk since it was loaded: reload first");
      json old_eff = effective(cur.overrides), new_eff = effective(fresh_j);
      ojson changes = ojson::array();
      for(auto &s : spec->settings)
        if(old_eff[s.key] != new_eff[s.key])
          changes.push_back(ojson{{"key", s.key}, {"old", ojson::parse(old_eff[s.key].dump())}, {"new", ojson::parse(new_eff[s.key].dump())}});
      if(changes.empty()) throw SaveError("nothing changed");
      time_t t = time(nullptr);
      struct tm lt;
      localtime_r(&t, &lt);
      char stamp[32];
      strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &lt);
      if(cur.exists) {
        fs::create_directories(root + "/backups");
        std::string base = spec->file.substr(0, spec->file.size() - 5);
        std::replace(base.begin(), base.end(), '/', '_');
        std::ofstream(root + "/backups/" + base + "." + stamp + ".json") << cur.text;
      }
      fs::create_directories(fs::path(path).parent_path());
      std::string tmp = path + ".tmp";
      { std::ofstream f(tmp); f << fresh.dump(2) << "\n"; }
      fs::rename(tmp, path);
      ojson rec = ojson::object();
      rec["time"] = oca::model_settings::now_iso();
      rec["actor"] = actor.empty() ? user() : actor;
      rec["note"] = n;
      rec["file"] = spec->file;
      rec["changes"] = changes;
      rec["before"] = ojson::parse(cur.overrides.dump());
      rec["after"] = fresh;
      std::ofstream(root + "/changes.jsonl", std::ios::app) << rec.dump() << "\n";
      ::flock(fd, LOCK_UN);
      ::close(fd);
      return json::parse(rec.dump());
    } catch(...) {
      ::flock(fd, LOCK_UN);
      ::close(fd);
      throw;
    }
  }

  // put back the overrides a change record started from (its 'before'), as a new recorded change
  json restore(const json &record, const std::string &note, const std::string &actor = "", bool confirm_block = false) const {
    json before = record.contains("before") && record["before"].is_object() ? record["before"] : json::object();
    return save(before, read(), note.empty() ? "restore " + record.value("time", "") : note, actor, confirm_block);
  }

  static std::string user() {
    const char *u = getenv("USER");
    if(u && *u) return u;
    struct passwd *pw = getpwuid(getuid());
    return pw ? pw->pw_name : "unknown";
  }

 private:
  std::vector<std::string> check_trade(const json &o, bool confirm_block) const {
    std::vector<std::string> errors;
    // the trader's own load (a temp file, as the trader would read it)
    char tmpl[] = "/tmp/oca_settings_check_XXXXXX";
    int fd = mkstemp(tmpl);
    if(fd >= 0) {
      std::string body = o.dump();
      if(::write(fd, body.data(), body.size()) < 0) {}
      ::close(fd);
      try { oca::trader::TradeSettings::load(tmpl); }
      catch(const std::exception &e) {
        std::string m = e.what();
        for(size_t p; (p = m.find(tmpl)) != std::string::npos;) m.replace(p, strlen(tmpl), "trade_settings.json");
        errors.push_back(m);
      }
      ::unlink(tmpl);
    }
    json e = effective(o);
    // the times as Python's settings_store reads them (int(h) * 60 + int(m) of "H:MM")
    auto loose = [](const json &v, int &out) {
      if(!v.is_string()) return false;
      std::string t = v.get<std::string>();
      size_t c = t.find(':');
      if(c == std::string::npos || t.find(':', c + 1) != std::string::npos) return false;
      static const std::regex num("\\s*[+-]?[0-9]+\\s*");
      std::string h = t.substr(0, c), m = t.substr(c + 1);
      if(!std::regex_match(h, num) || !std::regex_match(m, num)) return false;
      out = std::stoi(h) * 60 + std::stoi(m);
      return true;
    };
    int tm[4];
    bool times_ok = true;
    const char *tk[] = {"entry_start", "entry_end", "manage_end", "flatten_at"};
    for(int i = 0; i < 4; i++) if(!loose(e[tk[i]], tm[i])) times_ok = false;
    if(!times_ok) errors.push_back("entry_start, entry_end, manage_end and flatten_at must be HH:MM");
    else if(!(tm[0] < tm[1] && tm[1] <= tm[2] && tm[2] < tm[3]))
      errors.push_back("the times must run entry_start < entry_end <= manage_end < flatten_at");
    for(const char *k : {"max_position_dollars", "max_risk_per_trade", "max_total_exposure", "max_open_positions", "max_daily_loss",
                         "virtual_cash", "short_risk_per_trade", "short_max_margin", "short_max_daily_loss",
                         "hold_virtual_cash", "hold_plan_dollars"}) {
      const json &v = e[k];
      if(!v.is_number() || v.get<double>() <= 0) errors.push_back(std::string(k) + " must be over 0");
    }
    if(e["max_risk_per_trade"].is_number() && e["max_position_dollars"].is_number() &&
       e["max_risk_per_trade"].get<double>() > e["max_position_dollars"].get<double>())
      errors.push_back("max_risk_per_trade must not be over max_position_dollars");
    if(e["downtrend_gate"] == "block" && !confirm_block)
      errors.push_back("downtrend_gate 'block' refuses entries: it stays 'record' until the owner's OK (confirm it in the save dialog)");
    return errors;
  }

  std::vector<std::string> check_model(const json &o) const {
    // the run's own rules (model_settings.h), on scratch storage of each kind
    std::map<std::string, int> ints;
    std::map<std::string, double> dbls;
    std::map<std::string, bool> bools;
    std::map<std::string, std::string> strs;
    std::map<std::string, std::vector<std::string>> lists;
    std::vector<oca::model_settings::Field> fields;
    for(auto &s : spec->settings) {
      if(s.kind == "int") fields.push_back({s.key, 'i', &ints[s.key]});
      else if(s.kind == "float") fields.push_back({s.key, 'f', &dbls[s.key]});
      else if(s.kind == "bool") fields.push_back({s.key, 'b', &bools[s.key]});
      else if(s.kind == "list") fields.push_back({s.key, 'l', &lists[s.key]});
      else fields.push_back({s.key, 's', &strs[s.key]});
    }
    try { oca::model_settings::apply_doc(o, fields); }
    catch(const std::exception &e) { return {e.what()}; }
    std::vector<std::string> errors;
    json e = effective(o);
    auto &ch = catalog().choices;
    for(auto &s : spec->settings) {
      const json &v = e[s.key];
      if(s.kind == "int" && s.key != "min_bars" && v.get<long long>() < (s.key == "candidates" ? 0 : 1))
        errors.push_back(s.key + " must be " + (s.key == "candidates" ? "0 or more" : "over 0"));
      if(s.kind == "float" && v.get<double>() < 0) errors.push_back(s.key + " must not be negative");
      if(s.kind == "time" && !hhmm_ok(v)) errors.push_back(s.key + " must be a US Eastern time HH:MM");
      if(s.kind == "choice") {
        auto &c = ch.at(s.key);
        if(std::find(c.begin(), c.end(), v.get<std::string>()) == c.end()) {
          std::string m;
          for(auto &x : c) m += (m.empty() ? "" : ", ") + x;
          errors.push_back(s.key + " must be one of " + m);
        }
      }
      if(s.kind == "list" && s.key == "quotes" && v.empty()) errors.push_back("quotes needs at least one quote currency");
    }
    return errors;
  }

  std::vector<std::string> check_manager(const json &o) const {
    std::vector<std::string> unknown, errors;
    for(auto &kv : o.items()) if(!spec->find(kv.key())) unknown.push_back(kv.key());
    if(!unknown.empty()) {
      std::sort(unknown.begin(), unknown.end());
      std::string m;
      for(auto &u : unknown) m += (m.empty() ? "" : ", ") + u;
      return {"unknown keys: " + m};
    }
    json e = effective(o);
    for(const char *k : {"cadence_min", "catchup_min", "timeout_sec", "cycle_sec", "every_min", "offset_min", "follow_every_min", "follow_offset_min"}) {
      if(!e.contains(k)) continue;
      if(!e[k].is_number_integer() || e[k].get<long long>() < 0) errors.push_back(std::string(k) + " must be a whole number");
      else if((std::string(k) == "cadence_min" || std::string(k) == "every_min" || std::string(k) == "cycle_sec") && e[k].get<long long>() == 0)
        errors.push_back(std::string(k) + " must be above 0");
    }
    if(e.contains("shorts_enabled") && !e["shorts_enabled"].is_boolean()) errors.push_back("shorts_enabled must be true or false");
    auto &jobs = catalog().manager_jobs;
    auto jobs_ok = [&](const json &js, const std::string &where) {
      if(!js.is_array() || js.empty()) { errors.push_back(where + ": jobs must be a list of job names"); return; }
      for(auto &j : js)
        if(!j.is_string() || std::find(jobs.begin(), jobs.end(), j.get<std::string>()) == jobs.end())
          errors.push_back(where + ": unknown job " + py_dump(j));
    };
    if(e.contains("daily")) {
      if(!e["daily"].is_array()) errors.push_back("daily must be a list");
      else for(auto &d : e["daily"]) {
        if(!d.is_object() || !hhmm_ok(d.value("at", json()))) { errors.push_back("daily: each entry needs \"at\": \"HH:MM\""); continue; }
        std::string at = d["at"];
        jobs_ok(d.value("jobs", json()), "daily " + at);
        if(d.contains("days")) {
          bool ok = d["days"].is_array();
          if(ok) for(auto &x : d["days"]) if(!x.is_number_integer() || x.get<long long>() < 0 || x.get<long long>() > 6) ok = false;
          if(!ok) errors.push_back("daily " + at + ": days must be weekdays 0 (Monday) to 6 (Sunday)");
        }
      }
    }
    if(e.contains("tasks")) {
      if(!e["tasks"].is_array()) errors.push_back("tasks must be a list");
      else for(auto &t : e["tasks"]) {
        if(!t.is_object() || !t.value("every_min", json()).is_number_integer() || t["every_min"].get<long long>() <= 0) {
          errors.push_back("tasks: every_min must be a whole number above 0");
          continue;
        }
        jobs_ok(t.value("jobs", json()), "tasks");
      }
    }
    if(e.contains("flatten_at") && !hhmm_ok(e["flatten_at"])) errors.push_back("flatten_at must be a US Eastern time HH:MM");
    std::string unit;
    if(spec->name == "oca_trader_manager") {
      unit = defaults()["mode"];
      std::string m = e.value("mode", json("")).is_string() ? e.value("mode", std::string()) : "";
      if(m != "virtual" && m != "paper" && m != "live_preview")
        errors.push_back("mode must be virtual, paper or live_preview (live is refused in this version)");
      else if(m != unit) errors.push_back("mode must stay " + unit + " (this unit's mode)");
    }
    if(errors.empty()) {      // the manager's own load (manager.h), as it reloads the file
      char tmpl[] = "/tmp/oca_manager_check_XXXXXX";
      int fd = mkstemp(tmpl);
      if(fd >= 0) {
        std::string body = o.dump();
        if(::write(fd, body.data(), body.size()) < 0) {}
        ::close(fd);
        std::string kind = spec->name;
        try { oca::mgr::load_config(kind, tmpl, spec->name == "oca_trader_manager" && unit != "virtual" ? unit : ""); }
        catch(const std::exception &ex) {
          std::string m = ex.what();
          for(size_t p; (p = m.find(tmpl)) != std::string::npos;) m.replace(p, strlen(tmpl), spec->file);
          errors.push_back(m);
        }
        ::unlink(tmpl);
      }
    }
    return errors;
  }

  // json.dumps of a scalar, as the Python checks word it
  static std::string py_dump(const json &j) { return j.dump(); }
};

// every recorded change of every settings file, oldest first
inline std::vector<json> history(const std::string &data_root) {
  std::vector<json> out;
  std::ifstream in(data_root + "/db/settings/changes.jsonl");
  std::string line;
  while(std::getline(in, line)) {
    try { out.push_back(json::parse(line)); } catch(...) {}
  }
  return out;
}

// the files of a data root: the trader, the models, the managers; trader units: each non-virtual trader unit with
// a config folder (etc/oca_trader_manager/coinbase/<mode>.json, live_preview always on production)
inline std::vector<const Spec *> specs_for(bool production) {
  std::vector<const Spec *> out;
  for(auto &s : catalog().specs) {
    if(s.name == "oca_trader_manager" && s.file != "oca_trader_manager.json" && !production) continue;
    out.push_back(&s);
  }
  return out;
}

// text <-> value for the window
inline std::string to_text(const Setting &s, const json &v) {
  if(v.is_null()) return "";
  if(s.kind == "symbols" || s.kind == "list") {
    std::string out;
    for(auto &x : v) out += (out.empty() ? "" : ", ") + x.get<std::string>();
    return out;
  }
  if(s.kind == "json") return v.dump();
  if(v.is_boolean()) return v.get<bool>() ? "true" : "false";
  if(v.is_number_float()) {
    char b[64];
    snprintf(b, sizeof(b), "%g", v.get<double>());
    return b;
  }
  if(v.is_string()) return v.get<std::string>();
  return v.dump();
}

// a field's text -> its value, or the problem in plain words (SaveError)
inline json from_text(const Setting &s, const std::string &text_in) {
  std::string t = text_in;
  t.erase(0, t.find_first_not_of(" \t\r\n"));
  while(!t.empty() && isspace((unsigned char)t.back())) t.pop_back();
  auto &ch = catalog().choices;
  if(s.kind == "float") {
    try { size_t n; double v = std::stod(t, &n); if(n != t.size()) throw 1; return v; } catch(...) { throw SaveError("a number, like 2.5"); }
  }
  if(s.kind == "int") {
    try { size_t n; long long v = std::stoll(t, &n); if(n != t.size()) throw 1; return v; } catch(...) { throw SaveError("a whole number"); }
  }
  if(s.kind == "bool") {
    std::string l = t;
    for(auto &c : l) c = (char)tolower((unsigned char)c);
    if(l == "true" || l == "yes" || l == "1" || l == "on") return true;
    if(l == "false" || l == "no" || l == "0" || l == "off") return false;
    throw SaveError("true or false");
  }
  if(s.kind == "time") {
    if(!hhmm_ok(json(t))) throw SaveError("a US Eastern time HH:MM, like 22:00");
    return t;
  }
  if(s.kind == "choice") {
    auto it = ch.find(s.key);
    std::string m;
    if(it != ch.end()) {
      for(auto &x : it->second) { if(x == t) return t; m += (m.empty() ? "" : ", ") + x; }
    }
    throw SaveError("one of " + m);
  }
  if(s.kind == "symbols" || s.kind == "list") {
    json out = json::array();
    std::string cur;
    for(char c : t + ",") {
      if(c == ',' || c == ';') {
        cur.erase(0, cur.find_first_not_of(" \t"));
        while(!cur.empty() && isspace((unsigned char)cur.back())) cur.pop_back();
        if(!cur.empty()) {
          if(s.kind == "symbols") for(auto &x : cur) x = (char)toupper((unsigned char)x);
          out.push_back(cur);
        }
        cur.clear();
      } else cur += c;
    }
    return out;
  }
  if(s.kind == "json") {
    try { return json::parse(t); } catch(...) { throw SaveError("JSON, like [{\"at\": \"00:40\", \"jobs\": [\"validate\"]}]"); }
  }
  return t;
}

}  // namespace store
}  // namespace ocamon

#endif  // __OCAMON_SETTINGS_STORE_H__
