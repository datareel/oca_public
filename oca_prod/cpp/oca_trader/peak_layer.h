// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/25/2026
// Date Last Modified: 11/25/2026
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
// peak_layer.h: which peak_overlays layer the trader lays over its settings this pass (OSA's session overlays,
// claude_code_docs OCA_PEAK_HOUR_OVERLAYS_HANDOFF_20261125.md). Crypto trades around the clock, so OCA's sessions are
// the market's peak hours from the core's CIP market profile (screeners/cip/reports/cip_peak_hours.csv, written by
// oca_cip_run; cpp/oca_cip/peak.h): an hour of the week is a peak hour when its activity is at or above 1.2 (peak.h
// DEFAULT_THRESHOLD, the same runs as peak_windows).
//
//   weekend   Saturday and Sunday ET, when the settings have a weekend layer
//   peak      inside a market peak window
//   shoulder  the hour before a peak window starts or the hour after it ends
//   off_peak  every other hour
//
// No profile (no file, no hour at or above the threshold): no layer. Rules-based research, not financial advice.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_TRADER_PEAK_LAYER_H__
#define __OCA_TRADER_PEAK_LAYER_H__

#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "oca_clock.h"

namespace oca {
namespace trader {

static const double PEAK_LAYER_THRESHOLD = 1.2;   // cpp/oca_cip/peak.h DEFAULT_THRESHOLD

// activity per hour of the week (NaN where the profile has none) from cip_peak_hours.csv ({} without the file)
inline std::vector<double> peak_activity(const std::string &csv_path) {
  std::ifstream in(csv_path);
  if(!in) return {};
  std::string line;
  if(!std::getline(in, line)) return {};
  auto split = [](const std::string &l) {
    std::vector<std::string> out;
    std::string cur;
    bool q = false;
    for(char c : l) {
      if(c == '"') q = !q;
      else if(c == ',' && !q) { out.push_back(cur); cur.clear(); }
      else if(c != '\r') cur += c;
    }
    out.push_back(cur);
    return out;
  };
  auto head = split(line);
  long ch = -1, ca = -1;
  for(size_t i = 0; i < head.size(); i++) { if(head[i] == "how") ch = (long)i; if(head[i] == "activity") ca = (long)i; }
  if(ch < 0 || ca < 0) return {};
  std::vector<double> a(168, std::nan(""));
  bool any = false;
  while(std::getline(in, line)) {
    auto f = split(line);
    if((size_t)std::max(ch, ca) >= f.size()) continue;
    char *e1 = nullptr, *e2 = nullptr;
    long how = std::strtol(f[ch].c_str(), &e1, 10);
    double v = std::strtod(f[ca].c_str(), &e2);
    if(!e1 || *e1 || f[ch].empty() || how < 0 || how >= 168 || !e2 || *e2 || f[ca].empty()) continue;
    a[how] = v;
    any = true;
  }
  return any ? a : std::vector<double>{};
}

// the layer name for hour of the week `how` (0 = Monday 00:00 ET); "" without a profile
inline std::string peak_layer_for(const std::vector<double> &activity, int how, bool weekend_layer) {
  if(weekend_layer && how >= 5 * 24) return "weekend";
  if(activity.size() != 168) return "";
  auto hot = [&](int h) { double v = activity[((h % 168) + 168) % 168]; return !std::isnan(v) && v >= PEAK_LAYER_THRESHOLD; };
  bool any = false;
  for(int h = 0; h < 168; h++) any = any || hot(h);
  if(!any) return "";
  if(hot(how)) return "peak";
  if(hot(how + 1) || hot(how - 1)) return "shoulder";
  return "off_peak";
}

}  // namespace trader
}  // namespace oca

#endif  // __OCA_TRADER_PEAK_LAYER_H__
