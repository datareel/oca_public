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
// registry.h: the OCA model core registry (oca_public python/oca_cores/registry.py's twin, the same files):
//
//   $OCA_DATA/cores/registry.json     {"cores": {"public": {"added": "...", "node": "", "owner": ""}, ...},
//                                      "production": "public", "version": 1}
//   $OCA_DATA/cores/<name>/core.json  a core's manifest (manifest_defaults())
//
// No registry file = one core, 'public', production, its data root the main $OCA_DATA. The production core uses the
// main root; a dev core uses $OCA_DATA/cores/<name>/ with the same layout. OCA_CORE_MAIN_DATA keeps the main root
// for child processes. This is the production checkout (REPO_ROLE production): only the production core may run
// paper or live; every other core runs virtual or replay. Promotion: only from 23:55 ET to 01:00 ET with no open
// position or working order in the production root's ledgers for the OCA day (force overrides). Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CORES_REGISTRY_H__
#define __OCA_CORES_REGISTRY_H__

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"
#include "oca_clock.h"

namespace oca {
namespace cores {

using namespace oca::clock;
using json = nlohmann::json;   // sorted keys: the files are written with Python's sort_keys=True

static const char *PUBLIC = "public";
static const char *REPO_ROLE = "production";   // oca_public's is "dev"

struct CoreError : std::runtime_error {
  explicit CoreError(const std::string &m) : std::runtime_error(m) {}
};

inline const std::vector<std::string> &reserved() { static const std::vector<std::string> v{"cores", "all", "none", "main"}; return v; }
inline const std::vector<std::string> &run_modes() { static const std::vector<std::string> v{"live", "paper", "virtual", "replay"}; return v; }
inline const std::vector<std::string> &dev_run_modes() { static const std::vector<std::string> v{"virtual", "replay"}; return v; }
inline const std::vector<std::string> &data_modes() { static const std::vector<std::string> v{"shadow", "independent"}; return v; }
inline const std::vector<std::string> &models() { static const std::vector<std::string> v{"cip", "tam", "fam"}; return v; }
inline const std::vector<std::string> &api_names() { static const std::vector<std::string> v{"virtual", "coinbase"}; return v; }
inline const std::vector<std::string> &list_keys() { static const std::vector<std::string> v{"daytrade_top"}; return v; }
inline const std::map<std::string, std::vector<std::string>> &stages() {
  static const std::map<std::string, std::vector<std::string>> s{
      {"cip", {"universe", "indicators", "cip_score", "daytrade", "lists", "intraday", "regression", "trading", "risk"}},
      {"tam", {"universe", "indicators", "tam_score", "plans", "regression", "risk"}},
      {"fam", {"universe", "fundamentals", "fam_score", "plans", "regression", "risk"}}};
  return s;
}
// ROOT_VARS: variable -> sub folder of the core's root ("" = the root)
inline const std::vector<std::pair<std::string, std::string>> &root_vars() {
  static const std::vector<std::pair<std::string, std::string>> v{
      {"OCA_DATA", ""}, {"OCAdata", ""}, {"OCAetc", "etc"}, {"OCAdb", "db"}, {"OCAvar", "var"}, {"OCAproc", "proc"},
      {"OCAlogs", "logs"}, {"OCAscreeners", "screeners"}, {"OCAprofiles", "profiles"}, {"OCAtrading", "trading"}};
  return v;
}
static const int PROMOTE_FROM = 23 * 60 + 55, PROMOTE_UNTIL = 60;   // minutes of the ET day

inline bool in(const std::vector<std::string> &v, const std::string &s) { return std::find(v.begin(), v.end(), s) != v.end(); }
inline std::string joined(const std::vector<std::string> &v) {
  std::string o;
  for(size_t i = 0; i < v.size(); i++) o += (i ? ", " : "") + v[i];
  return o;
}
inline std::string py_repr(const json &j) {   // %r of a str (or the JSON text of anything else)
  if(j.is_string()) return "'" + j.get<std::string>() + "'";
  if(j.is_null()) return "None";
  return j.dump();
}

inline json manifest_defaults() {
  return json{{"name", ""}, {"owner", ""}, {"base", PUBLIC}, {"version", 1}, {"models", json::array({"cip"})},
              {"run_mode", "virtual"}, {"data_mode", "shadow"}, {"node", ""}, {"api", "virtual"}, {"market", "spot"},
              {"cip_settings", json::array()}, {"lists", json::object()}, {"weights", json::object()},
              {"stages", json::object()}, {"web", json::object()}, {"agent", json::object()},
              {"public_name", ""}};     // its code name on ocacore.com (owner 12/09/2026); the real name stays private
}

inline std::string dumps(const json &j) { return j.dump(2, ' ', true) + "\n"; }   // json.dumps(indent=2, sort_keys=True)

inline std::string join_path(const std::string &a, const std::string &b) {
  if(b.empty()) return a;
  return a.empty() || a.back() == '/' ? a + b : a + "/" + b;
}
inline bool exists(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0; }
inline bool is_dir(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }

inline void make_dirs(const std::string &p) {
  std::string cur;
  for(size_t i = 0; i <= p.size(); i++) {
    if(i == p.size() || p[i] == '/') {
      if(!cur.empty() && !is_dir(cur) && mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) throw CoreError("cannot make " + cur);
    }
    if(i < p.size()) cur += p[i];
  }
}

inline void atomic_write(const std::string &path, const std::string &text) {
  std::string dir = path.substr(0, path.rfind('/'));
  make_dirs(dir);
  std::string tmpl = dir + "/.XXXXXX.tmp";
  std::vector<char> b(tmpl.begin(), tmpl.end());
  b.push_back(0);
  int fd = mkstemps(b.data(), 4);
  if(fd < 0) throw CoreError("cannot write " + path);
  size_t off = 0;
  while(off < text.size()) {
    ssize_t n = ::write(fd, text.data() + off, text.size() - off);
    if(n <= 0) { close(fd); unlink(b.data()); throw CoreError("cannot write " + path); }
    off += (size_t)n;
  }
  close(fd);
  if(rename(b.data(), path.c_str()) != 0) { unlink(b.data()); throw CoreError("cannot write " + path); }
}

inline json read_json(const std::string &path) {
  std::ifstream f(path);
  if(!f) throw CoreError("cannot read " + path);
  std::stringstream ss;
  ss << f.rdbuf();
  try { return json::parse(ss.str()); }
  catch(const std::exception &e) { throw CoreError("cannot read " + path + ": " + e.what()); }
}

inline std::string abspath(std::string p) {
  if(p.rfind("~", 0) == 0) { const char *h = getenv("HOME"); p = std::string(h ? h : "") + p.substr(1); }
  if(p.empty() || p[0] != '/') { char cwd[4096]; if(getcwd(cwd, sizeof(cwd))) p = join_path(cwd, p); }
  // normalize . and .. and repeated slashes (os.path.abspath)
  std::vector<std::string> parts;
  std::stringstream ss(p);
  std::string x;
  while(std::getline(ss, x, '/')) {
    if(x.empty() || x == ".") continue;
    if(x == "..") { if(!parts.empty()) parts.pop_back(); }
    else parts.push_back(x);
  }
  std::string o;
  for(auto &q : parts) o += "/" + q;
  return o.empty() ? "/" : o;
}

// The main data root: OCA_CORE_MAIN_DATA, else OCA_DATA, else OCAdata, else ~/oca_data
inline std::string main_data_dir() {
  for(const char *k : {"OCA_CORE_MAIN_DATA", "OCA_DATA", "OCAdata"}) {
    const char *v = getenv(k);
    if(v && *v) return abspath(v);
  }
  return abspath("~/oca_data");
}

inline std::string registry_path(const std::string &main) { return main + "/cores/registry.json"; }

inline bool good_name(const std::string &n) {
  if(n.empty() || n.size() > 32 || !(n[0] >= 'a' && n[0] <= 'z')) return false;
  for(char c : n) if(!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
  return !in(reserved(), n);
}
inline const std::string &check_name(const std::string &n) {
  if(!good_name(n))
    throw CoreError("bad core name '" + n + "': lower case letters, digits, - and _, starting with a letter, at most 32 (not " + joined(reserved()) + ")");
  return n;
}

inline json default_registry() {
  return json{{"version", 1}, {"production", PUBLIC}, {"cores", {{PUBLIC, {{"owner", ""}, {"node", ""}}}}}};
}

inline json load_registry(const std::string &main) {
  std::string path = registry_path(main);
  if(!exists(path)) return default_registry();
  json d = read_json(path);
  if(!d.is_object() || !d.contains("cores") || !d["cores"].is_object() || d["cores"].empty())
    throw CoreError(path + ": needs a \"cores\" object with at least one core");
  for(auto &kv : d["cores"].items()) {
    check_name(kv.key());
    if(!kv.value().is_object()) throw CoreError(path + ": core " + kv.key() + " must be an object");
  }
  json prod = d.contains("production") ? d["production"] : json();
  if(!prod.is_string() || !d["cores"].contains(prod.get<std::string>()))
    throw CoreError(path + ": production core " + py_repr(prod) + " is not in its cores");
  return d;
}

inline void save_registry(const std::string &main, const json &d) { atomic_write(registry_path(main), dumps(d)); }

inline std::vector<std::string> core_names(const json &reg) {
  std::vector<std::string> v;
  for(auto &kv : reg["cores"].items()) v.push_back(kv.key());
  std::sort(v.begin(), v.end());
  return v;
}

inline std::string production(const json &reg) { return reg["production"].get<std::string>(); }

inline std::string core_root(const std::string &main, const std::string &name, const json &reg) {
  if(!reg["cores"].contains(name)) {
    std::vector<std::string> n = core_names(reg);
    throw CoreError("unknown core '" + name + "' (cores: " + joined(n) + ")");
  }
  return name == production(reg) ? main : main + "/cores/" + name;
}

inline std::string str_of(const json &m, const char *k) { return m[k].is_string() ? m[k].get<std::string>() : std::string("\x01"); }

// Raise CoreError on a manifest the programs can't trust. production: is this the production core.
inline bool hhmm(const json &x) {
  if(!x.is_string()) return false;
  std::string s = x.get<std::string>();
  return s.size() == 5 && s[2] == ':' && isdigit((unsigned char)s[0]) && isdigit((unsigned char)s[1]) && isdigit((unsigned char)s[3]) &&
         isdigit((unsigned char)s[4]) && std::stoi(s.substr(0, 2)) < 24 && std::stoi(s.substr(3, 2)) < 60;
}
inline bool number(const json &v) { return v.is_number(); }   // nlohmann keeps booleans apart from numbers

// the agent block (agent.h; registry.py check_agent); throws CoreError on a bad key or value
inline void check_agent(const json &ag, const std::string &where) {
  for(auto &kv : ag.items()) {
    const std::string &k = kv.key();
    const json &v = kv.value();
    auto one_of = [&](std::initializer_list<const char *> ok) { if(!v.is_string()) return false; for(auto o : ok) if(v.get<std::string>() == o) return true; return false; };
    auto whole = [&](long long lo, long long hi) { return v.is_number_integer() && v.get<long long>() >= lo && v.get<long long>() <= hi; };
    if(k == "enabled" || k == "own_trades" || k == "live_ok" || k == "event_crypto_only" || k == "web_search") { if(!v.is_boolean()) throw CoreError(where + ": agent." + k + " must be true or false"); }
    else if(k == "backend") { if(!one_of({"claude_code", "api", "command"})) throw CoreError(where + ": agent.backend must be claude_code, api or command"); }
    else if(k == "auth") { if(!one_of({"api_key", "cli"})) throw CoreError(where + ": agent.auth must be api_key or cli"); }
    else if(k == "reply") { if(!one_of({"file", "stdout"})) throw CoreError(where + ": agent.reply must be file or stdout"); }
    else if(k == "model" || k == "key_env" || k == "key_file") { if(!v.is_string()) throw CoreError(where + ": agent." + k + " must be a string"); }
    else if(k == "timeout_sec") { if(!whole(30, 1800)) throw CoreError(where + ": agent.timeout_sec must be a whole number 30-1800"); }
    else if(k == "every_min") { if(!whole(1, 1440)) throw CoreError(where + ": agent.every_min must be a whole number 1-1440"); }
    else if(k == "kill_if_net_negative_days") { if(!v.is_null() && !whole(1, 365)) throw CoreError(where + ": agent.kill_if_net_negative_days must be a whole number 1-365"); }
    else if(k == "max_cost_usd_per_day") { if(!v.is_null() && (!number(v) || !(v.get<double>() > 0))) throw CoreError(where + ": agent.max_cost_usd_per_day must be a number above 0"); }
    else if(k == "price_usd_per_mtok") {
      bool ok = v.is_null() || (v.is_object() && v.size() == 2 && v.contains("in") && v.contains("out"));
      if(ok && !v.is_null()) for(auto &x : v) if(!number(x) || x.get<double>() < 0) ok = false;
      if(!ok) throw CoreError(where + ": agent.price_usd_per_mtok must be {\"in\": number, \"out\": number}");
    } else if(k == "windows") {
      bool ok = v.is_array();
      // 11/27: a window may carry its own interval in minutes, ["HH:MM", "HH:MM", every_min]
      if(ok) for(auto &w : v)
        if(!w.is_array() || (w.size() != 2 && w.size() != 3) || !hhmm(w[0]) || !hhmm(w[1]) ||
           (w.size() == 3 && !(w[2].is_number_integer() && w[2].get<long long>() >= 1 && w[2].get<long long>() <= 1440))) ok = false;
      if(!ok) throw CoreError(where + ": agent.windows must be a list of [\"HH:MM\", \"HH:MM\"] (US Eastern)");
    } else if(k == "command") {
      bool ok = v.is_array();
      if(ok) for(auto &x : v) if(!x.is_string()) ok = false;
      if(!ok) throw CoreError(where + ": agent.command must be a list of strings (an argv)");
    } else throw CoreError(where + ": unknown agent key '" + k + "'");
  }
}

inline const json &check_manifest(const json &m, bool is_production, const std::string &where_in = "") {
  std::string where = where_in.empty() ? (m.contains("name") && m["name"].is_string() ? m["name"].get<std::string>() : "?") : where_in;
  json defs = manifest_defaults();
  std::vector<std::string> unknown;
  for(auto &kv : m.items()) if(!defs.contains(kv.key()) && kv.key() != "role") unknown.push_back(kv.key());
  if(!unknown.empty()) throw CoreError(where + ": unknown manifest keys: " + joined(unknown));
  std::string run = str_of(m, "run_mode");
  if(!in(run_modes(), run)) throw CoreError(where + ": run_mode " + py_repr(m["run_mode"]) + " is not one of " + joined(run_modes()));
  bool dev_repo = std::string(REPO_ROLE) == "dev";
  if(!in(dev_run_modes(), run) && (dev_repo || !is_production))
    throw CoreError(where + ": run_mode " + run + " refused: " +
                    (dev_repo ? "DEV (oca_public) runs virtual only" : "only the production core may run paper or live"));
  if(!in(data_modes(), str_of(m, "data_mode")))
    throw CoreError(where + ": data_mode " + py_repr(m["data_mode"]) + " is not one of " + joined(data_modes()));
  if(!in(api_names(), str_of(m, "api"))) throw CoreError(where + ": api " + py_repr(m["api"]) + " is not one of " + joined(api_names()));
  std::string market = str_of(m, "market");
  if(market != "spot" && market != "futures") throw CoreError(where + ": market must be spot or futures");
  if(!m["models"].is_array()) throw CoreError(where + ": models must be a list");
  for(auto &x : m["models"])
    if(!x.is_string() || !in(models(), x.get<std::string>()))
      throw CoreError(where + ": unknown model " + py_repr(x) + " (models: " + joined(models()) + ")");
  if(!m["stages"].is_null()) {
    if(!m["stages"].is_object()) throw CoreError(where + ": stages must be an object");
    for(auto &kv : m["stages"].items()) {
      if(!in(models(), kv.key())) throw CoreError(where + ": stages for unknown model '" + kv.key() + "'");
      if(!kv.value().is_object()) throw CoreError(where + ": stages for " + kv.key() + " must be an object");
      std::vector<std::string> bad;
      for(auto &st : kv.value().items()) if(!in(stages().at(kv.key()), st.key())) bad.push_back(st.key());
      if(!bad.empty()) throw CoreError(where + ": unknown " + kv.key() + " stages: " + joined(bad));
    }
  }
  if(!m["lists"].is_object()) throw CoreError(where + ": lists must be an object");
  for(auto &kv : m["lists"].items()) if(!in(list_keys(), kv.key())) throw CoreError(where + ": unknown list size '" + kv.key() + "'");
  bool ok = m["cip_settings"].is_array();
  if(ok) for(auto &x : m["cip_settings"]) if(!x.is_string()) ok = false;
  if(!ok) throw CoreError(where + ": cip_settings must be a list of strings");
  if(!m["public_name"].is_string()) throw CoreError(where + ": public_name must be a string");
  // the AI agent core (agent.h; OSA's ai_trader keys, 11/25; registry.py check_agent)
  if(!m["agent"].is_object()) throw CoreError(where + ": agent must be an object");
  check_agent(m["agent"], where);
  if(m["agent"].value("enabled", false) && (is_production || run != "virtual") && !(m["agent"].contains("live_ok") && m["agent"]["live_ok"] == true))
    throw CoreError(where + ": the agent runs only on a dev core in virtual mode");
  return m;
}

// The core's manifest with the defaults filled in, checked; role from the registry
inline json manifest(const std::string &main, const std::string &name, const json &reg) {
  std::string root = core_root(main, name, reg);
  bool is_prod = name == production(reg);
  json m = manifest_defaults();
  m["name"] = name;
  if(is_prod) { m["role"] = "production"; m["data_mode"] = "independent"; }
  std::string path = (is_prod ? main + "/cores/" + name : root) + "/core.json";
  if(exists(path)) {
    json d = read_json(path);
    if(!d.is_object()) throw CoreError(path + " must be an object");
    for(auto &kv : d.items()) if(kv.key() != "role") m[kv.key()] = kv.value();
  }
  m["role"] = is_prod ? "production" : "dev";
  check_manifest(m, is_prod, path);
  return m;
}

struct Core {
  std::string name, root, main;
  json manifest;
  bool production() const { return manifest["role"] == "production"; }
};

// The selected core: name, else OCA_CORE, else the production core
inline Core resolve(const std::string &name_in = "") {
  Core c;
  c.main = main_data_dir();
  json reg = load_registry(c.main);
  const char *e = getenv("OCA_CORE");
  c.name = !name_in.empty() ? name_in : (e && *e) ? std::string(e) : production(reg);
  check_name(c.name);
  c.root = core_root(c.main, c.name, reg);
  c.manifest = manifest(c.main, c.name, reg);
  return c;
}

// The environment that points every OCA program at the core. Production = {} (nothing changes).
inline std::vector<std::pair<std::string, std::string>> env_for(const std::string &name = "") {
  Core c = resolve(name);
  std::vector<std::pair<std::string, std::string>> out;
  if(c.production()) return out;
  out.push_back({"OCA_CORE", c.name});
  out.push_back({"OCA_CORE_MAIN_DATA", c.main});
  for(auto &rv : root_vars()) out.push_back({rv.first, rv.second.empty() ? c.root : c.root + "/" + rv.second});
  std::sort(out.begin(), out.end());
  return out;
}

inline std::string utc_iso(int64_t t) {
  int64_t days = floor_div(t, 86400), sod = t - days * 86400;
  int y; unsigned m, d;
  civil_from_days(days, y, m, d);
  char b[32];
  snprintf(b, sizeof(b), "%04d-%02u-%02uT%02d:%02d:%02dZ", y, m, d, (int)(sod / 3600), (int)(sod % 3600 / 60), (int)(sod % 60));
  return b;
}

// Add a dev core: registry entry + a manifest with the defaults. Refuses an existing name.
inline std::string init(const std::string &main, const std::string &name, const std::string &owner = "",
                        const std::string &node = "", const std::string &base = PUBLIC, int64_t now = 0) {
  check_name(name);
  json reg = load_registry(main);
  if(reg["cores"].contains(name)) throw CoreError("core " + name + " already exists");
  if(!reg["cores"].contains(base)) throw CoreError("unknown base core '" + base + "'");
  if(!now) now = (int64_t)time(nullptr);
  reg["cores"][name] = json{{"owner", owner}, {"node", node}, {"added", utc_iso(now)}};
  json m = manifest_defaults();
  m["name"] = name; m["owner"] = owner; m["node"] = node; m["base"] = base;
  std::string root = main + "/cores/" + name;
  atomic_write(root + "/core.json", dumps(m));
  save_registry(main, reg);
  return root;
}

inline std::vector<std::string> list_dir(const std::string &p) {
  std::vector<std::string> v;
  DIR *d = opendir(p.c_str());
  if(!d) return v;
  while(dirent *e = readdir(d)) { std::string n = e->d_name; if(n != "." && n != "..") v.push_back(n); }
  closedir(d);
  std::sort(v.begin(), v.end());
  return v;
}

// Open positions or working orders in the production root's ledgers for an OCA day (trading/*/*/<day>.jsonl):
// 'api/mode: product' strings. A ledger line with "open": true or "working": true counts (the last line per product).
inline std::vector<std::string> open_positions(const std::string &main, const std::string &day) {
  std::vector<std::string> found;
  std::string trading = main + "/trading";
  if(!is_dir(trading)) return found;
  for(auto &api : list_dir(trading)) {
    if(!is_dir(trading + "/" + api)) continue;
    for(auto &mode : list_dir(trading + "/" + api)) {
      std::string path = trading + "/" + api + "/" + mode + "/" + day + ".jsonl";
      if(!exists(path)) continue;
      std::map<std::string, bool> state;
      std::ifstream f(path);
      std::string line;
      while(std::getline(f, line)) {
        json r;
        try { r = json::parse(line); } catch(const std::exception &) { continue; }
        if(!r.is_object() || !r.contains("product_id")) continue;
        const json &p = r["product_id"];
        bool truthy_p = p.is_string() ? !p.get<std::string>().empty() : !(p.is_null() || p == false || p == 0);
        if(!truthy_p || !p.is_string()) continue;
        auto truthy = [&](const char *k) {
          if(!r.contains(k)) return false;
          const json &v = r[k];
          if(v.is_boolean()) return v.get<bool>();
          if(v.is_number()) return v.get<double>() != 0;
          if(v.is_string()) return !v.get<std::string>().empty();
          if(v.is_array() || v.is_object()) return !v.empty();
          return false;
        };
        state[p.get<std::string>()] = truthy("open") || truthy("working");
      }
      for(auto &kv : state) if(kv.second) found.push_back(api + "/" + mode + ": " + kv.first);
    }
  }
  return found;
}

// Make `name` the production core (registry only); now: UTC seconds
inline json set_production(const std::string &main, const std::string &name, int64_t now, bool force = false) {
  json reg = load_registry(main);
  core_root(main, name, reg);
  if(production(reg) == name) return reg;
  if(!force) {
    Local et = to_et(now);
    int mod = et.minute_of_day();
    if(!(mod >= PROMOTE_FROM || mod < PROMOTE_UNTIL))
      throw CoreError("promotion only between 23:55 and 01:00 ET (after the flatten); --force overrides");
    std::string day = mod < PROMOTE_UNTIL ? to_et(now - 3600).date() : et.date();
    std::vector<std::string> held = open_positions(main, day);
    if(!held.empty()) throw CoreError("production still holds or works orders: " + joined(held) + "; --force overrides");
  }
  reg["production"] = name;
  save_registry(main, reg);
  return reg;
}

// The trader's gate: is the named core ("" = OCA_CORE, else production) the production core?
inline bool is_production_core(const std::string &name) { return resolve(name).production(); }

}  // namespace cores
}  // namespace oca

#endif  // __OCA_CORES_REGISTRY_H__
