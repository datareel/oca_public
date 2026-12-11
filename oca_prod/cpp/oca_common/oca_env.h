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
// oca_env.h: where an OCA program finds everything. Nothing in oca_prod names a host or an absolute path: every
// path comes from the environment bash/env/set_vars.sh exports, with the same names oca_public uses:
//
//   OCA_HOME   the oca_prod checkout              (default: none; programs that need it say so)
//   OCA_DATA   the one data root (OCAdata is the same value)  (default: $HOME/oca_data)
//   OCA_NODE   the node name in logs and status files       (default: the short host name)
//   OCA_CORE   the model core to run              (default: empty = the registry's production core)
//
// and the folders under OCA_DATA: etc/ (settings, oca.env), db/ (object databases), var/ (caches, work files),
// proc/ (process states), logs/, cores/ (registry.json and the dev cores' roots).
//
// $OCA_DATA/etc/oca.env holds node settings as KEY=VALUE lines (# comments, optional quotes, no shell expansion).
// A variable already in the environment wins over the file, so a test can point a program anywhere.
// ----------------------------------------------------------- //
#ifndef __OCA_ENV_H__
#define __OCA_ENV_H__

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <map>
#include <string>

#include <unistd.h>

namespace oca {

inline std::string trim(const std::string &s) {
  size_t a = s.find_first_not_of(" \t\r\n");
  if(a == std::string::npos) return "";
  size_t b = s.find_last_not_of(" \t\r\n");
  return s.substr(a, b - a + 1);
}

// Reads KEY=VALUE lines; "export KEY=VALUE" is accepted; surrounding single or double quotes are removed
inline std::map<std::string, std::string> read_env_file(const std::string &path) {
  std::map<std::string, std::string> out;
  std::ifstream in(path);
  std::string line;
  while(std::getline(in, line)) {
    std::string t = trim(line);
    if(t.empty() || t[0] == '#') continue;
    if(t.compare(0, 7, "export ") == 0) t = trim(t.substr(7));
    size_t eq = t.find('=');
    if(eq == std::string::npos || eq == 0) continue;
    std::string key = trim(t.substr(0, eq));
    std::string val = trim(t.substr(eq + 1));
    if(val.size() >= 2 && (val[0] == '"' || val[0] == '\'') && val.back() == val[0]) val = val.substr(1, val.size() - 2);
    bool ok = !key.empty();
    for(char c : key)
      if(!(isalnum((unsigned char)c) || c == '_')) ok = false;
    if(ok) out[key] = val;
  }
  return out;
}

struct Env {
  std::string home;     // OCA_HOME
  std::string data;     // OCA_DATA
  std::string core;     // OCA_CORE ("" = production)
  std::string node;     // OCA_NODE (default: the short host name)
  std::map<std::string, std::string> file;   // $OCA_DATA/etc/oca.env

  std::string etc() const { return data + "/etc"; }
  std::string db() const { return data + "/db"; }
  std::string var() const { return data + "/var"; }
  std::string proc() const { return data + "/proc"; }
  std::string logs() const { return data + "/logs"; }
  std::string cores() const { return data + "/cores"; }

  // A setting: the process environment first, then oca.env, then the fallback
  std::string get(const std::string &key, const std::string &fallback = "") const {
    const char *v = getenv(key.c_str());
    if(v && *v) return v;
    auto it = file.find(key);
    return it != file.end() ? it->second : fallback;
  }
};

inline Env load_env() {
  Env e;
  const char *v = getenv("OCA_DATA");
  if(!(v && *v)) v = getenv("OCAdata");   // the same value, oca_public's second name
  if(v && *v) {
    e.data = v;
  } else {
    const char *h = getenv("HOME");
    e.data = std::string(h && *h ? h : ".") + "/oca_data";
  }
  while(e.data.size() > 1 && e.data.back() == '/') e.data.pop_back();
  e.file = read_env_file(e.data + "/etc/oca.env");
  e.home = e.get("OCA_HOME");
  e.core = e.get("OCA_CORE");
  e.node = e.get("OCA_NODE");
  if(e.node.empty()) {
    char h[256] = {0};
    if(gethostname(h, sizeof(h) - 1) == 0) e.node = h;
    size_t dot = e.node.find('.');
    if(dot != std::string::npos) e.node.resize(dot);
    if(e.node.empty()) e.node = "node";
  }
  return e;
}

}  // namespace oca

#endif  // __OCA_ENV_H__
