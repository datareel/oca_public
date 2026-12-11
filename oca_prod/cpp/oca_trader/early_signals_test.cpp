// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/08/2026
// Date Last Modified: 12/08/2026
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
// early_signals_test: early_signals.h's reads on files it writes in a scratch folder: the order flow window (prints
// buy share, book depth ratio), the last hour's volume against the bars before it, BTC's 4 hour change (and no read
// on stale bars), the ET no-long window (and one that wraps midnight) and the token unlock window.
//
//   early_signals_test DIR       (a scratch folder); exit 0 = every check passed
// ----------------------------------------------------------- //
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>

#include "early_signals.h"

using namespace oca;
using namespace oca::trader;
namespace fs = std::filesystem;

static int bad = 0, good = 0;
#define CHECK(cond, what) do { if(cond) good++; else { bad++; std::cout << "FAIL " << what << "\n"; } } while(0)

static std::string iso(int64_t t) {
  int64_t days = t / 86400, s = t % 86400;
  // civil from days (Howard Hinnant)
  days += 719468;
  int64_t era = (days >= 0 ? days : days - 146096) / 146097;
  unsigned doe = (unsigned)(days - era * 146097);
  unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
  int64_t y = (int64_t)yoe + era * 400;
  unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
  unsigned d = doy - (153 * mp + 2) / 5 + 1, m = mp < 10 ? mp + 3 : mp - 9;
  if(m <= 2) y++;
  char b[40];
  snprintf(b, sizeof(b), "%04lld-%02u-%02uT%02lld:%02lld:%02lldZ", (long long)y, m, d, (long long)(s / 3600), (long long)(s % 3600 / 60), (long long)(s % 60));
  return b;
}

int main(int argc, char **argv) {
  if(argc < 2) { std::cerr << "usage: early_signals_test DIR\n"; return 2; }
  std::string dir = argv[1], mk = dir + "/oca_market";
  fs::remove_all(dir);
  int64_t now = clock::days_from_civil(2026, 12, 8) * 86400 + 18 * 3600;      // 13:00 ET
  std::string day = clock::day_string(clock::oca_day(now));
  fs::create_directories(mk + "/trades/" + day); fs::create_directories(mk + "/books/" + day);
  fs::create_directories(mk + "/candles/ONE_HOUR/" + day);
  {
    std::ofstream t(mk + "/trades/" + day + "/AAA-USD.jsonl"), b(mk + "/books/" + day + "/AAA-USD.jsonl");
    // two hours ago (outside the window): sellers; the last hour: 0.7 and 0.5 buy share
    t << "{\"time\": \"" << iso(now - 7200) << "\", \"product_id\": \"AAA-USD\", \"buy_share\": 0.1}\n";
    t << "{\"time\": \"" << iso(now - 1800) << "\", \"product_id\": \"AAA-USD\", \"buy_share\": 0.7}\n";
    t << "{\"time\": \"" << iso(now - 600) << "\", \"product_id\": \"AAA-USD\", \"buy_share\": 0.5}\n";
    b << "{\"time\": \"" << iso(now - 1200) << "\", \"bid_depth_2pct_usd\": 400000, \"ask_depth_2pct_usd\": 100000}\n";
    b << "{\"time\": \"" << iso(now - 300) << "\", \"bid_depth_2pct_usd\": 100000, \"ask_depth_2pct_usd\": 100000}\n";
  }
  auto f = early::flow(mk, "AAA-USD", now, 60);
  CHECK(f.prints == 2 && std::fabs(f.buy_share - 0.6) < 1e-9, "flow: two prints in the window, buy share 0.6");
  CHECK(f.books == 2 && std::fabs(f.book_ratio - 2.0) < 1e-9, "flow: book ratio is the geometric mean (4 and 1 -> 2)");
  auto none = early::flow(mk, "BBB-USD", now, 60);
  CHECK(none.prints == 0 && none.books == 0 && std::isnan(none.buy_share), "flow: no files, no read");
  CHECK(early::flow("", "AAA-USD", now, 60).prints == 0, "flow: no market folder, no read");

  Bars bars;
  for(int i = 0; i < 60; i++) { bars.time.push_back(now - (60 - i) * 300); bars.open.push_back(1); bars.high.push_back(1);
                                bars.low.push_back(1); bars.close.push_back(1); bars.volume.push_back(i >= 48 ? 3.0 : 1.0); }
  CHECK(std::fabs(early::last_hour_volume_x(&bars) - 3.0) < 1e-9, "volume: last hour 3x the bars before it");
  Bars few = bars; few.volume.resize(40); few.close.resize(40);
  CHECK(std::isnan(early::last_hour_volume_x(&few)), "volume: under 4 hours of bars, no read");
  CHECK(std::isnan(early::last_hour_volume_x(nullptr)), "volume: no bars, no read");

  {
    std::ofstream c(mk + "/candles/ONE_HOUR/" + day + "/BTC-USD.jsonl");
    double px[] = {100, 100, 99, 98, 97, 96};          // the last closed bar starts an hour before now
    for(int i = 0; i < 6; i++) c << "{\"start\": \"" << iso(now - (6 - i) * 3600) << "\", \"close\": " << px[i] << "}\n";
    c << "{\"start\": \"" << iso(now) << "\", \"close\": 50}\n";     // still forming: ignored
  }
  double b4 = early::btc_change_4h(mk, now);
  CHECK(std::fabs(b4 - (96.0 / 100.0 - 1)) < 1e-9, "btc: 4 closed bars back (100 -> 96), the forming bar ignored");
  CHECK(std::isnan(early::btc_change_4h(mk, now + 5 * 3600)), "btc: stale bars, no read");

  clock::Local l = clock::to_et(now);
  CHECK(l.hour == 13, "clock: the test time is 13:00 ET");
  CHECK(early::in_et_window(now, "12:00", "14:00") && !early::in_et_window(now, "04:00", "08:00"), "window: 12-14 holds 13:00, 04-08 does not");
  CHECK(early::in_et_window(now, "22:00", "14:00") && !early::in_et_window(now, "", ""), "window: a window over midnight; none when empty");

  fs::create_directories(dir + "/etc");
  {
    std::ofstream u(dir + "/etc/oca_unlocks.json");
    u << "{\"unlocks\": [{\"product\": \"PUMP-USD\", \"start\": \"2026-12-11\", \"end\": \"2026-12-14\", \"note\": \"6.9B PUMP\"},"
         " {\"product\": \"WET-USD\", \"start\": \"2026-12-20\"}]}";
  }
  std::string u = early::unlock_near(dir + "/etc/oca_unlocks.json", "PUMP-USD", now, 7);
  CHECK(u.find("2026-12-11 to 2026-12-14") != std::string::npos && u.find("6.9B PUMP") != std::string::npos, "unlock: PUMP inside 7 days");
  CHECK(early::unlock_near(dir + "/etc/oca_unlocks.json", "PUMP-USD", now, 2).empty(), "unlock: PUMP not inside 2 days");
  CHECK(early::unlock_near(dir + "/etc/oca_unlocks.json", "WET-USD", now, 7).empty(), "unlock: WET 12 days out");
  CHECK(early::unlock_near(dir + "/etc/oca_unlocks.json", "PUMP-USD", now + 7 * 86400, 7).empty(), "unlock: after the end");
  CHECK(early::unlock_near(dir + "/etc/missing.json", "PUMP-USD", now, 7).empty(), "unlock: no file");

  std::cout << good << " passed, " << bad << " failed\n";
  return bad ? 1 : 0;
}
