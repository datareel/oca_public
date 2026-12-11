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
// settings_store_test: the settings window's store without the window (settings_store.h), for
// automate/tests/settings_store_parity.py.
//
//   settings_store_test check ROOT FILE 'JSON'          the problems of a set of overrides (a JSON list)
//   settings_store_test save ROOT FILE 'JSON' NOTE [--confirm-block]   save the values; prints the record or {"error"}
//   settings_store_test restore ROOT INDEX NOTE         restore the record at INDEX of the history
//   settings_store_test files                           the catalog's files
// FILE: trade_settings.json or a path under etc/ (oca_cip.json, oca_hold_manager/tam.json, ...).
// ----------------------------------------------------------- //
#include <iostream>

#include "settings_store.h"

using namespace ocamon;
using json = nlohmann::json;

int main(int argc, char **argv) {
  std::string cmd = argc > 1 ? argv[1] : "";
  if(cmd == "files") {
    for(auto &s : store::catalog().specs) std::cout << s.file << " " << s.kind << " " << s.settings.size() << "\n";
    return 0;
  }
  if(cmd == "restore" && argc >= 5) {
    auto h = store::history(argv[2]);
    size_t i = std::stoul(argv[3]);
    if(i >= h.size()) { std::cout << json{{"error", "no such record"}}.dump() << "\n"; return 1; }
    const store::Spec *sp = store::catalog().find(h[i].value("file", "trade_settings.json"));
    if(!sp) { std::cout << json{{"error", "unknown file"}}.dump() << "\n"; return 1; }
    store::Store st(*sp, argv[2]);
    try { std::cout << st.restore(h[i], argv[4], "test").dump() << "\n"; }
    catch(const std::exception &e) { std::cout << json{{"error", e.what()}}.dump() << "\n"; return 1; }
    return 0;
  }
  if((cmd != "check" && cmd != "save") || argc < 5) {
    std::cerr << "usage: settings_store_test check|save ROOT FILE JSON [NOTE] | restore ROOT INDEX NOTE | files\n";
    return 64;
  }
  const store::Spec *sp = store::catalog().find(argv[3]);
  if(!sp) { std::cerr << "unknown file " << argv[3] << "\n"; return 64; }
  store::Store st(*sp, argv[2]);
  json v = json::parse(argv[4]);
  if(cmd == "check") { std::cout << json(st.check(v, argc > 5 && std::string(argv[5]) == "--confirm-block")).dump() << "\n"; return 0; }
  std::string note = argc > 5 ? argv[5] : "";
  bool confirm = argc > 6 && std::string(argv[6]) == "--confirm-block";
  try { std::cout << st.save(v, st.read(), note, "test", confirm).dump() << "\n"; }
  catch(const std::exception &e) { std::cout << json{{"error", e.what()}}.dump() << "\n"; return 1; }
  return 0;
}
