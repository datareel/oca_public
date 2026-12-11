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
// py_json.h: records written exactly as oca_public's Python writes them, so the C++ and the Python files are
// byte-equal: json.dumps(row, allow_nan=True) with the default separators ", " and ": ", ensure_ascii (non-ASCII
// as \uXXXX, surrogate pairs above the BMP), keys in the record's order, floats as Python's repr (the shortest
// digits that read back the same; exponent form when the decimal point is 5+ places left or 17+ places right),
// NaN / Infinity / -Infinity, true / false / null, ints as ints. Also Python's float() of a string. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PY_JSON_H__
#define __OCA_PY_JSON_H__

#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace oca {
namespace py {

// repr(float)
inline std::string repr(double v) {
  if(std::isnan(v)) return "NaN";
  if(std::isinf(v)) return v > 0 ? "Infinity" : "-Infinity";
  if(v == 0) return std::signbit(v) ? "-0.0" : "0.0";
  char buf[64];
  auto r = std::to_chars(buf, buf + sizeof(buf), v, std::chars_format::scientific);
  std::string s(buf, r.ptr);                       // [-]d[.ddd]e[+-]XX, the shortest round trip digits
  bool neg = s[0] == '-';
  if(neg) s.erase(0, 1);
  size_t e = s.find('e');
  std::string mant = s.substr(0, e);
  int exp10 = std::stoi(s.substr(e + 1));
  std::string digits;
  for(char c : mant) if(c != '.') digits += c;
  int decpt = exp10 + 1;                           // value = 0.digits x 10^decpt
  std::string out;
  if(decpt <= -4 || decpt > 16) {                  // exponent form, as Python's 'r'
    out = digits.substr(0, 1);
    if(digits.size() > 1) out += "." + digits.substr(1);
    int x = decpt - 1;
    char eb[16];
    snprintf(eb, sizeof(eb), "e%c%02d", x < 0 ? '-' : '+', x < 0 ? -x : x);
    out += eb;
  } else if(decpt <= 0) {
    out = "0." + std::string((size_t)-decpt, '0') + digits;
  } else if((size_t)decpt >= digits.size()) {
    out = digits + std::string((size_t)decpt - digits.size(), '0') + ".0";
  } else {
    out = digits.substr(0, (size_t)decpt) + "." + digits.substr((size_t)decpt);
  }
  return neg ? "-" + out : out;
}

// float(s) for a decimal string (None / "" / junk -> NaN, as records.num)
inline double num(const std::string &s) {
  if(s.empty()) return std::numeric_limits<double>::quiet_NaN();
  const char *b = s.c_str();
  while(*b == ' ' || *b == '\t' || *b == '\n') b++;
  std::string t(b);
  while(!t.empty() && (t.back() == ' ' || t.back() == '\t' || t.back() == '\n')) t.pop_back();
  if(t.empty()) return std::numeric_limits<double>::quiet_NaN();
  std::string lower;
  for(char c : t) lower += (char)tolower((unsigned char)c);
  std::string sg = lower[0] == '-' || lower[0] == '+' ? lower.substr(1) : lower;
  if(sg == "nan") return std::numeric_limits<double>::quiet_NaN();
  if(sg == "inf" || sg == "infinity") return lower[0] == '-' ? -INFINITY : INFINITY;
  for(char c : t)
    if(!(isdigit((unsigned char)c) || c == '.' || c == 'e' || c == 'E' || c == '-' || c == '+' || c == '_'))
      return std::numeric_limits<double>::quiet_NaN();
  std::string clean;
  for(char c : t) if(c != '_') clean += c;
  char *end = nullptr;
  double v = strtod(clean.c_str(), &end);
  if(!end || *end) return std::numeric_limits<double>::quiet_NaN();
  return v;
}

// Python's sum() of floats (3.12 on: Neumaier compensated summation, CPython builtin_sum_impl), so a C++ total is
// the same double as the Python one
class Sum {
public:
  void add(double x) {
    double t = r_ + x;
    if(std::fabs(r_) >= std::fabs(x)) c_ += (r_ - t) + x;
    else c_ += (x - t) + r_;
    r_ = t;
  }
  double value() const { return (c_ != 0 && std::isfinite(c_)) ? r_ + c_ : r_; }
private:
  double r_ = 0.0, c_ = 0.0;
};

// A JSON string as json.dumps writes it (ensure_ascii)
inline std::string quote(const std::string &s) {
  std::string o = "\"";
  for(size_t i = 0; i < s.size(); i++) {
    unsigned char c = (unsigned char)s[i];
    switch(c) {
      case '"': o += "\\\""; continue;
      case '\\': o += "\\\\"; continue;
      case '\n': o += "\\n"; continue;
      case '\r': o += "\\r"; continue;
      case '\t': o += "\\t"; continue;
      case '\b': o += "\\b"; continue;
      case '\f': o += "\\f"; continue;
    }
    if(c < 0x20) { char b[8]; snprintf(b, sizeof(b), "\\u%04x", c); o += b; continue; }
    if(c < 0x80) { o += (char)c; continue; }
    // UTF-8 -> code point
    uint32_t cp = 0;
    int extra = 0;
    if((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; }
    else if((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
    else if((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
    else { cp = 0xFFFD; }
    for(int k = 0; k < extra && i + 1 < s.size(); k++) cp = (cp << 6) | ((unsigned char)s[++i] & 0x3F);
    char b[16];
    if(cp >= 0x10000) {
      cp -= 0x10000;
      snprintf(b, sizeof(b), "\\u%04x\\u%04x", 0xD800 + (cp >> 10), 0xDC00 + (cp & 0x3FF));
    } else snprintf(b, sizeof(b), "\\u%04x", cp);
    o += b;
  }
  return o + "\"";
}

// One value of a record
struct Value {
  enum Kind { NUL, BOOL, INT, FLOAT, STR } kind = NUL;
  bool b = false;
  long long i = 0;
  double f = 0;
  std::string s;
  static Value null() { return Value(); }
  static Value boolean(bool x) { Value v; v.kind = BOOL; v.b = x; return v; }
  static Value integer(long long x) { Value v; v.kind = INT; v.i = x; return v; }
  static Value number(double x) { Value v; v.kind = FLOAT; v.f = x; return v; }
  static Value str(const std::string &x) { Value v; v.kind = STR; v.s = x; return v; }
  std::string dump() const {
    switch(kind) {
      case NUL: return "null";
      case BOOL: return b ? "true" : "false";
      case INT: return std::to_string(i);
      case FLOAT: return repr(f);
      case STR: return quote(s);
    }
    return "null";
  }
  double as_float() const {
    if(kind == FLOAT) return f;
    if(kind == INT) return (double)i;
    if(kind == BOOL) return b ? 1.0 : 0.0;
    return std::numeric_limits<double>::quiet_NaN();
  }
  bool is_nan() const { return kind == FLOAT && std::isnan(f); }
};

// A record: keys in a fixed order (a records.py layout)
struct Row {
  std::vector<std::pair<std::string, Value>> kv;
  Value &operator[](const std::string &k) {
    for(auto &p : kv) if(p.first == k) return p.second;
    kv.push_back({k, Value()});
    return kv.back().second;
  }
  const Value *get(const std::string &k) const {
    for(auto &p : kv) if(p.first == k) return &p.second;
    return nullptr;
  }
  double f(const std::string &k) const { const Value *v = get(k); return v ? v->as_float() : std::numeric_limits<double>::quiet_NaN(); }
  std::string s(const std::string &k) const { const Value *v = get(k); return v && v->kind == Value::STR ? v->s : ""; }
  std::string dumps() const {
    std::string o = "{";
    for(size_t i = 0; i < kv.size(); i++) {
      if(i) o += ", ";
      o += quote(kv[i].first) + ": " + kv[i].second.dump();
    }
    return o + "}";
  }
};

// records.ordered(row, layout): exactly the layout's keys, in order (missing = null)
inline Row ordered(const Row &r, const std::vector<std::string> &layout) {
  Row o;
  for(auto &k : layout) {
    const Value *v = r.get(k);
    o.kv.push_back({k, v ? *v : Value()});
  }
  return o;
}

}  // namespace py
}  // namespace oca

#endif  // __OCA_PY_JSON_H__
