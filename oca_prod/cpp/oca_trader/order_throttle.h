// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/20/2026
// Date Last Modified: 11/21/2026
// Copyright (c) 2022-2026 DataReel Software Development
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
// order_throttle.h: the per-minute order throttle of the live broker (12/10/2026 safeguards). Every order sent to
// Coinbase (buys, sells, exits, flattens, the test order) is counted in <mode dir>/order_times.txt (one Unix time a
// line, shared by every process of the mode under an flock); when live_max_orders_per_minute orders were sent in the
// last 60 s, the next one is refused before it leaves the program, so a runaway loop stops. Lines older than an hour
// are dropped. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_ORDER_THROTTLE_H__
#define __OCA_ORDER_THROTTLE_H__

#include <fcntl.h>
#include <cerrno>
#include <sys/file.h>
#include <unistd.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace oca {
namespace trader {

// "" = allowed (and counted); otherwise why it was refused (nothing counted)
inline std::string order_throttle_take(const std::string &mode_dir, long long per_minute, int64_t now) {
  if(per_minute <= 0) return "live_max_orders_per_minute is 0: no order may be sent";
  std::string path = mode_dir + "/order_times.txt";
  std::error_code ec;
  std::filesystem::create_directories(mode_dir, ec);
  int fd = open(path.c_str(), O_RDWR | O_CREAT, 0600);
  if(fd < 0) return "cannot open " + path + " (the order throttle): no order sent";
  int lk;
  while((lk = flock(fd, LOCK_EX)) != 0 && errno == EINTR) {}
  if(lk != 0) { close(fd); return "cannot lock " + path + " (the order throttle): no order sent"; }
  std::vector<int64_t> keep;
  {
    std::ifstream in(path);
    int64_t t;
    while(in >> t) if(t > now - 3600 && t <= now + 60) keep.push_back(t);
  }
  long long recent = 0;
  for(int64_t t : keep) if(t > now - 60) recent++;
  std::string why;
  if(recent >= per_minute)
    why = std::to_string(recent) + " orders sent in the last 60 s: live_max_orders_per_minute is " + std::to_string(per_minute) +
          " (a runaway loop stops here; check the trader before turning anything back on)";
  else {
    keep.push_back(now);
    std::ostringstream o;
    for(int64_t t : keep) o << t << "\n";
    std::string txt = o.str();
    if(ftruncate(fd, 0) != 0 || pwrite(fd, txt.data(), txt.size(), 0) != (ssize_t)txt.size()) why = "cannot write " + path + ": no order sent";
  }
  flock(fd, LOCK_UN);
  close(fd);
  return why;
}

}  // namespace trader
}  // namespace oca

#endif  // __OCA_ORDER_THROTTLE_H__
