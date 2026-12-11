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
// model_settings.h: the live model settings files (oca_public python/oca_common/model_settings.py's twin; personal 11/20:
// "everything needs to be configurable so we make live adjustments at any time"): <run root>/etc/oca_cip.json,
// oca_tam.json and oca_fam.json, read at the start of every run (no restart).
//
//   keys        the settings struct's field names (Field list); a key left out keeps its default
//   precedence  command line flags given, then the file, then the code defaults
//   a bad file  an unknown key or a wrong type refuses the WHOLE file: an ERROR line, the defaults (plus flags) for the
//               run, and <root>/var/oca_settings_problems.json records it (the process check shows a WARN) until the
//               file is good again
//   types       int: a whole number; float: a number; bool: true / false; str: a string; list: a JSON array of strings
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_MODEL_SETTINGS_H__
#define __OCA_MODEL_SETTINGS_H__

#include <algorithm>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace oca {
namespace model_settings {

using json = nlohmann::json;

struct Field {
  std::string name;
  char type;              // i int, f float, b bool, s string, l list of strings
  void *ptr;
};

struct Error : std::runtime_error { explicit Error(const std::string &m) : std::runtime_error(m) {} };

// parse: check the whole file first (nothing is set unless every key is good), then set the fields
inline size_t apply_doc(const json &doc, const std::vector<Field> &fields) {
  if(!doc.is_object()) throw Error("the file must hold a JSON object");
  std::vector<std::string> unknown;
  for(auto it = doc.begin(); it != doc.end(); ++it) {
    bool known = false;
    for(auto &f : fields) if(f.name == it.key()) known = true;
    if(!known) unknown.push_back(it.key());
  }
  if(!unknown.empty()) {
    std::sort(unknown.begin(), unknown.end());
    std::string m;
    for(auto &u : unknown) m += (m.empty() ? "" : ", ") + u;
    throw Error("unknown keys: " + m);
  }
  for(auto &f : fields) {      // the field order, as the Python checks it
    if(!doc.contains(f.name)) continue;
    const json &v = doc[f.name];
    switch(f.type) {
      case 'b': if(!v.is_boolean()) throw Error(f.name + " must be true or false"); break;
      case 'i': if(!v.is_number_integer()) throw Error(f.name + " must be a whole number"); break;
      case 'f': if(!v.is_number()) throw Error(f.name + " must be a number"); break;
      case 's': if(!v.is_string()) throw Error(f.name + " must be a string"); break;
      case 'l': {
        bool ok = v.is_array();
        if(ok) for(auto &x : v) if(!x.is_string()) ok = false;
        if(!ok) throw Error(f.name + " must be a JSON array of strings");
        break;
      }
    }
  }
  size_t n = 0;
  for(auto &f : fields) {
    if(!doc.contains(f.name)) continue;
    const json &v = doc[f.name];
    switch(f.type) {
      case 'b': *(bool *)f.ptr = v.get<bool>(); break;
      case 'i': *(int *)f.ptr = (int)v.get<long long>(); break;
      case 'f': *(double *)f.ptr = v.get<double>(); break;
      case 's': *(std::string *)f.ptr = v.get<std::string>(); break;
      case 'l': { auto &l = *(std::vector<std::string> *)f.ptr; l.clear(); for(auto &x : v) l.push_back(x.get<std::string>()); break; }
    }
    n++;
  }
  return n;
}

inline std::string now_iso() {
  time_t t = time(nullptr);
  struct tm lt;
  localtime_r(&t, &lt);
  char b[40];
  strftime(b, sizeof(b), "%Y-%m-%dT%H:%M:%S%z", &lt);
  std::string s = b;           // +hhmm -> +hh:mm (isoformat)
  if(s.size() > 5) s.insert(s.size() - 2, ":");
  return s;
}

// var/oca_settings_problems.json: {name: {path, error, time}}; a good file (or none) drops its name
inline void record(const std::string &root, const std::string &name, const std::string &error, const std::string &path) {
  std::string p = root + "/var/oca_settings_problems.json";
  json doc = json::object();
  try { std::ifstream in(p); if(in) doc = json::parse(in); if(!doc.is_object()) doc = json::object(); } catch(...) { doc = json::object(); }
  if(error.empty() && !doc.contains(name)) return;
  if(error.empty()) doc.erase(name);
  else doc[name] = {{"error", error}, {"path", path}, {"time", now_iso()}};
  std::filesystem::create_directories(root + "/var");
  std::string tmp = p + ".tmp";
  { std::ofstream f(tmp); f << doc.dump(1); }
  std::filesystem::rename(tmp, p);
}

// load: the file over the fields' current values (the defaults), then `cli` (the flags given) on top.
// Returns the problem ('' when the file is good or missing); a bad file leaves every field at its default.
inline std::string load(const std::string &root, const std::string &name, const std::vector<Field> &fields,
                        const std::function<void()> &cli, const std::function<void(const std::string &)> &log) {
  std::string path = root + "/etc/" + name + ".json", problem;
  if(std::filesystem::exists(path)) {
    try {
      std::ifstream in(path);
      std::stringstream ss;
      ss << in.rdbuf();
      json doc;
      try { doc = json::parse(ss.str()); } catch(const std::exception &e) { throw Error(std::string("not valid JSON: ") + e.what()); }
      size_t n = model_settings::apply_doc(doc, fields);
      log("INFO settings: " + path + " (" + std::to_string(n) + " keys)");
    } catch(const std::exception &e) {
      problem = e.what();
      log("ERROR settings file " + path + " refused, the defaults are used: " + problem);
    }
  }
  try { record(root, name, problem, path); } catch(...) {}
  if(cli) cli();
  return problem;
}

}  // namespace model_settings
}  // namespace oca

#endif  // __OCA_MODEL_SETTINGS_H__
