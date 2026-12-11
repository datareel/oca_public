// ----------------------------------------------------------- //
// C++ Source File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/24/2026
// Date Last Modified: 11/24/2026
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
// trade_prints_test: trade_prints.h's summary of a JSON file of trades (automate/tests/trade_prints_parity.py).
//   trade_prints_test FILE PRODUCT STAMP
// ----------------------------------------------------------- //
#include <fstream>
#include <iostream>
#include <sstream>

#include "trade_prints.h"

int main(int argc, char **argv) {
  if(argc < 4) { std::cerr << "usage: trade_prints_test FILE PRODUCT STAMP\n"; return 2; }
  std::ifstream in(argv[1]);
  std::stringstream ss;
  ss << in.rdbuf();
  std::cout << oca::prints::summary(argv[2], nlohmann::json::parse(ss.str()), argv[3]).dumps() << "\n";
  return 0;
}
