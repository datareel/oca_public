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
// py_fmt.h: Python's number formatting and rounding, for text the C++ writes that the Python also writes:
// f"{x:.2f}", f"{x:+.1%}", f"{x:,.2f}", f"{x:.6g}", round(x, n), str(int), and the builtin sum() of a mix of ints
// and floats (ints added exactly while there are only ints; then Neumaier compensation for floats, plain adds
// for ints, as CPython 3.12). glibc's printf rounds the exact binary value half to even, as Python does.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PY_FMT_H__
#define __OCA_PY_FMT_H__

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "py_json.h"

namespace oca {
namespace py {

inline std::string special(double v) {
  if(std::isnan(v)) return "nan";
  return v > 0 ? "inf" : "-inf";
}

// f"{x:.{p}f}" (with an optional '+')
inline std::string f(double x, int p, bool plus = false) {
  if(!std::isfinite(x)) return (plus && !std::isnan(x) && x > 0 ? "+" : (plus && std::isnan(x) ? "+" : "")) + special(x);
  char b[512];
  snprintf(b, sizeof(b), plus ? "%+.*f" : "%.*f", p, x);
  return b;
}

// f"{x:.{p}%}" / f"{x:+.{p}%}"
inline std::string pct(double x, int p, bool plus = false) { return f(x * 100, p, plus) + "%"; }

// f"{x:,.{p}f}"
inline std::string comma(double x, int p) {
  std::string s = f(x, p);
  if(!std::isfinite(x)) return s;
  bool neg = s[0] == '-';
  if(neg) s.erase(0, 1);
  size_t dot = s.find('.');
  std::string ip = dot == std::string::npos ? s : s.substr(0, dot), fp = dot == std::string::npos ? "" : s.substr(dot);
  std::string o;
  int k = 0;
  for(int i = (int)ip.size() - 1; i >= 0; i--) {
    o.insert(o.begin(), ip[i]);
    if(++k % 3 == 0 && i > 0) o.insert(o.begin(), ',');
  }
  return (neg ? "-" : "") + o + fp;
}

// f"{x:.{p}g}" (Python's 'g': trailing zeros and a bare point removed, exponent with two digits at least)
inline std::string g(double x, int p) {
  if(!std::isfinite(x)) return special(x);
  char b[64];
  snprintf(b, sizeof(b), "%.*g", p, x);
  return b;
}

// round(x, n) for a float (n >= 0): the nearest n-digit decimal, read back as a float
inline double round(double x, int n) {
  if(!std::isfinite(x)) return x;
  char b[512];
  snprintf(b, sizeof(b), "%.*f", n, x);
  double r = strtod(b, nullptr);
  if(r == 0) r = std::copysign(0.0, x);     // round(-0.00001, 2) is -0.0
  return r;
}

// round(x) with no digits: an int, half to even
inline long long round_int(double x) { return (long long)std::nearbyint(x); }

// The builtin sum() of Values (ints and floats), as CPython 3.12 adds them
inline Value sum(const std::vector<Value> &items) {
  long long i_result = 0;
  size_t k = 0;
  for(; k < items.size(); k++) {
    if(items[k].kind == Value::INT || items[k].kind == Value::BOOL) i_result += items[k].kind == Value::INT ? items[k].i : items[k].b;
    else break;
  }
  if(k == items.size()) return Value::integer(i_result);
  double fr = (double)i_result + items[k].as_float();   // the int prefix plus the first float: a plain add
  double c = 0.0;
  for(k++; k < items.size(); k++) {
    const Value &it = items[k];
    if(it.kind == Value::FLOAT) {
      double x = it.f, t = fr + x;
      if(std::fabs(fr) >= std::fabs(x)) c += (fr - t) + x;
      else c += (x - t) + fr;
      fr = t;
    } else {
      fr += it.as_float();                             // an int in the float loop: a plain add
    }
  }
  if(c != 0 && std::isfinite(c)) fr += c;
  return Value::number(fr);
}

}  // namespace py
}  // namespace oca

#endif  // __OCA_PY_FMT_H__
