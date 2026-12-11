// ----------------------------------------------------------- //
// C++ Header File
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
// oca_args.h: checked numbers for command line options (review 11/21 S13): "--days x" or "--wait 5s" is an error
// naming the option, never a silent 0 as atoi / atof gave. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_ARGS_H__
#define __OCA_ARGS_H__

#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace oca {
namespace args {

inline int to_int(const std::string &text, const std::string &option) {
  errno = 0;
  char *end = nullptr;
  long v = std::strtol(text.c_str(), &end, 10);
  if(text.empty() || end == text.c_str() || *end != '\0' || errno == ERANGE || v < INT_MIN || v > INT_MAX)
    throw std::invalid_argument(option + " needs a whole number, not '" + text + "'");
  return (int)v;
}

inline double to_num(const std::string &text, const std::string &option) {
  errno = 0;
  char *end = nullptr;
  double v = std::strtod(text.c_str(), &end);
  if(text.empty() || end == text.c_str() || *end != '\0' || errno == ERANGE || !std::isfinite(v))
    throw std::invalid_argument(option + " needs a number, not '" + text + "'");
  return v;
}

}  // namespace args
}  // namespace oca

#endif  // __OCA_ARGS_H__
