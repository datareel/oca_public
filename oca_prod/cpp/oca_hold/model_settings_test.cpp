// ----------------------------------------------------------- //
// C++ Source Code File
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
// model_settings_test: one model settings load (cpp/oca_common/model_settings.h) printed as JSON, for
// automate/tests/model_settings_parity.py.
//
//   model_settings_test ROOT oca_cip|oca_tam|oca_fam [--source S] [--no-book]
//
// Prints {"problem": "...", "settings": {key: value, ...}} (the file's keys, in the field order) on stdout; the log
// lines go to stderr. Exit 0.
// ----------------------------------------------------------- //

#include <iostream>
#include <string>

#include "fam.h"
#include "signals.h"
#include "tam.h"

using namespace oca;
using json = nlohmann::json;

static json dump(const std::vector<model_settings::Field> &fields) {
  json o = json::object();
  for(auto &f : fields) {
    switch(f.type) {
      case 'b': o[f.name] = *(bool *)f.ptr; break;
      case 'i': o[f.name] = *(int *)f.ptr; break;
      case 'f': o[f.name] = *(double *)f.ptr; break;
      case 's': o[f.name] = *(std::string *)f.ptr; break;
      case 'l': o[f.name] = *(std::vector<std::string> *)f.ptr; break;
    }
  }
  return o;
}

int main(int argc, char **argv) {
  if(argc < 3) { std::cerr << "usage: model_settings_test ROOT oca_cip|oca_tam|oca_fam [--source S] [--no-book]\n"; return 64; }
  std::string root = argv[1], name = argv[2], source;
  bool no_book = false, source_given = false;
  for(int i = 3; i < argc; i++) {
    std::string a = argv[i];
    if(a == "--no-book") no_book = true;
    else if(a == "--source" && i + 1 < argc) { source = argv[++i]; source_given = true; }
  }
  auto log = [](const std::string &m) { std::cerr << m << "\n"; };
  json out;
  if(name == "oca_cip") {
    cip::Settings s;
    out["problem"] = model_settings::load(root, name, cip::settings_fields(s), [&]() {
      if(no_book) s.book = false;
      if(source_given) s.source = source;
    }, log);
    out["settings"] = dump(cip::settings_fields(s));
  } else if(name == "oca_tam") {
    hold::TamSettings s;
    out["problem"] = model_settings::load(root, name, hold::settings_fields(s), nullptr, log);
    out["settings"] = dump(hold::settings_fields(s));
  } else if(name == "oca_fam") {
    hold::FamSettings s;
    out["problem"] = model_settings::load(root, name, hold::settings_fields(s), nullptr, log);
    out["settings"] = dump(hold::settings_fields(s));
  } else { std::cerr << "model_settings_test: unknown name " << name << "\n"; return 64; }
  std::cout << out.dump() << "\n";
  return 0;
}
