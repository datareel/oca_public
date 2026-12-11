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
// cdp_jwt_test: prints the request JWT cdp_auth.h builds for a TEST key (automate/tests/cdp_jwt_check.py makes
// throw-away keys and checks the token with PyJWT). Reads the key like the trader does (COINBASE_TRADE_API_KEY /
// _SECRET from the environment only); the check script never gives it a real key.
//
//   cdp_jwt_test URI [NOW]
//   cdp_jwt_test --policy        load the key the way the trader does: "accepted" or the refusal (TRADE_KEYS_ACCEPTED)
// ----------------------------------------------------------- //
#include <iostream>

#include "cdp_auth.h"

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: cdp_jwt_test URI [NOW]\n"; return 2; }
  try {
    if(std::string(argv[1]) == "--policy") { oca::cdp::load_trade_key(); std::cout << "accepted\n"; return 0; }
    oca::cdp::Key k = oca::cdp::read_trade_key_env();
    std::cout << oca::cdp::build_jwt(k, argv[1], argc > 2 ? std::stoll(argv[2]) : 0) << "\n";
    return 0;
  } catch(const std::exception &e) { std::cerr << "cdp_jwt_test: " << e.what() << "\n"; return 2; }
}
