// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/21/2026
// Date Last Modified: 11/21/2026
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
// job_env_test: the managers' job environment allowlist (manager.h scrub_job_env, review 11/21 step 6): a job sees
// PATH, HOME, the OCA* variables and the other allowed names only; secrets that reached the manager are dropped.
//
//   job_env_test        exit 0 = every check passed
// ----------------------------------------------------------- //
#include <iostream>

#include "manager.h"

int main() {
  int bad = 0;
  setenv("WEBULL_LIVE_APP_SECRET", "x", 1); setenv("GITHUB_PERSONAL_ACCESS_TOKEN", "y", 1);
  setenv("COINBASE_TRADE_API_SECRET", "k", 1); setenv("RANDOM_THING", "1", 1); setenv("KEEP_ME", "2", 1);
  setenv("OCA_DATA", "/d", 1); setenv("OCAvar", "/v", 1); setenv("LC_ALL", "C", 1); setenv("DRSECRETS_DIR", "/s", 1);
  setenv("OCA_ENV_KEEP", "KEEP_ME", 1);
  oca::mgr::scrub_job_env();
  for(const char *gone : {"WEBULL_LIVE_APP_SECRET", "GITHUB_PERSONAL_ACCESS_TOKEN", "COINBASE_TRADE_API_SECRET", "RANDOM_THING"})
    if(getenv(gone)) { std::cout << "FAIL kept " << gone << "\n"; bad++; }
  for(const char *kept : {"PATH", "OCA_DATA", "OCAvar", "LC_ALL", "DRSECRETS_DIR", "KEEP_ME", "OCA_ENV_KEEP"})
    if(!getenv(kept)) { std::cout << "FAIL dropped " << kept << "\n"; bad++; }
  std::cout << "job env test: " << (bad ? "FAILED" : "all checks passed") << "\n";
  return bad ? 1 : 0;
}
