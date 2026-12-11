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
// pyobj.h: a Python value tree (None, bool, int, float, str, list, dict with its key order) for the files the
// trader writes the way oca_public's Python writes them: the ledger lines (json.dumps(record, default=str)), the
// virtual account (json.dump(state, indent=1, default=str)), the kill file. A numpy scalar read from a CSV (an
// int64 or a bool_) is not JSON serializable in Python, so default=str writes it as a string: Obj::numpy marks it.
// Parsing keeps the key order and the int / float difference (as json.loads), and reads NaN / Infinity.
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_PYOBJ_H__
#define __OCA_PYOBJ_H__

#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "nlohmann/json.hpp"
#include "py_json.h"

namespace oca {
namespace py {

struct Obj {
  enum Kind { NONE, BOOL, INT, FLOAT, STR, LIST, DICT } kind = NONE;
  bool b = false;
  long long i = 0;
  double f = 0;
  std::string s;
  bool numpy = false;                                  // a numpy int64 / bool_ (written as a string)
  std::vector<Obj> list;
  std::vector<std::pair<std::string, Obj>> dict;

  Obj() {}
  static Obj none() { return Obj(); }
  static Obj boolean(bool x, bool np = false) { Obj o; o.kind = BOOL; o.b = x; o.numpy = np; return o; }
  static Obj integer(long long x, bool np = false) { Obj o; o.kind = INT; o.i = x; o.numpy = np; return o; }
  static Obj number(double x) { Obj o; o.kind = FLOAT; o.f = x; return o; }
  static Obj str(const std::string &x) { Obj o; o.kind = STR; o.s = x; return o; }
  static Obj new_list() { Obj o; o.kind = LIST; return o; }
  static Obj new_dict() { Obj o; o.kind = DICT; return o; }
  static Obj opt(const double *x) { return x ? number(*x) : none(); }

  bool is_none() const { return kind == NONE; }
  bool is_nan() const { return kind == FLOAT && std::isnan(f); }
  bool has(const std::string &k) const {
    for(auto &p : dict) if(p.first == k) return true;
    return false;
  }
  const Obj *get(const std::string &k) const {
    for(auto &p : dict) if(p.first == k) return &p.second;
    return nullptr;
  }
  Obj *getp(const std::string &k) {
    for(auto &p : dict) if(p.first == k) return &p.second;
    return nullptr;
  }
  // d[k] = v: an existing key keeps its place, a new one goes last (a Python dict)
  Obj &set(const std::string &k, const Obj &v) {
    if(kind != DICT) { kind = DICT; dict.clear(); }
    for(auto &p : dict) if(p.first == k) { p.second = v; return p.second; }
    dict.push_back({k, v});
    return dict.back().second;
  }
  Obj &operator[](const std::string &k) {
    for(auto &p : dict) if(p.first == k) return p.second;
    return set(k, Obj());
  }
  bool pop(const std::string &k) {
    for(size_t x = 0; x < dict.size(); x++) if(dict[x].first == k) { dict.erase(dict.begin() + x); return true; }
    return false;
  }
  void push(const Obj &v) { if(kind != LIST) { kind = LIST; list.clear(); } list.push_back(v); }

  // Python's view
  double num() const {             // float(x) or NaN
    switch(kind) {
      case INT: return (double)i;
      case FLOAT: return f;
      case BOOL: return b ? 1.0 : 0.0;
      case STR: return py::num(s);
      default: return std::numeric_limits<double>::quiet_NaN();
    }
  }
  bool truthy() const {
    switch(kind) {
      case NONE: return false;
      case BOOL: return b;
      case INT: return i != 0;
      case FLOAT: return f != 0;
      case STR: return !s.empty();
      case LIST: return !list.empty();
      case DICT: return !dict.empty();
    }
    return false;
  }
  std::string text() const { return kind == STR ? s : ""; }
  // str(x) as Python prints it
  std::string pystr() const {
    switch(kind) {
      case NONE: return "None";
      case BOOL: return b ? "True" : "False";
      case INT: return std::to_string(i);
      case FLOAT: return std::isnan(f) ? "nan" : std::isinf(f) ? (f > 0 ? "inf" : "-inf") : repr(f);
      case STR: return s;
      default: return dumps();
    }
  }
  bool operator==(const Obj &o) const {
    if((kind == INT || kind == FLOAT || kind == BOOL) && (o.kind == INT || o.kind == FLOAT || o.kind == BOOL)) return num() == o.num();
    if(kind != o.kind) return false;
    if(kind == STR) return s == o.s;
    if(kind == NONE) return true;
    return dumps() == o.dumps();
  }
  bool operator!=(const Obj &o) const { return !(*this == o); }

  // json.dumps(self, default=str) (indent < 0) or json.dump(indent=n)
  std::string dumps(int indent = -1, int level = 0) const {
    switch(kind) {
      case NONE: return "null";
      case BOOL: return numpy ? quote(b ? "True" : "False") : (b ? "true" : "false");
      case INT: return numpy ? quote(std::to_string(i)) : std::to_string(i);
      case FLOAT: return repr(f);
      case STR: return quote(s);
      case LIST: {
        if(list.empty()) return "[]";
        std::string o = "[";
        for(size_t x = 0; x < list.size(); x++) {
          if(indent >= 0) o += "\n" + std::string((size_t)indent * (level + 1), ' ');
          else if(x) o += " ";
          o += list[x].dumps(indent, level + 1);
          if(x + 1 < list.size()) o += ",";
        }
        if(indent >= 0) o += "\n" + std::string((size_t)indent * level, ' ');
        return o + "]";
      }
      case DICT: {
        if(dict.empty()) return "{}";
        std::string o = "{";
        for(size_t x = 0; x < dict.size(); x++) {
          if(indent >= 0) o += "\n" + std::string((size_t)indent * (level + 1), ' ');
          else if(x) o += " ";
          o += quote(dict[x].first) + ": " + dict[x].second.dumps(indent, level + 1);
          if(x + 1 < dict.size()) o += ",";
        }
        if(indent >= 0) o += "\n" + std::string((size_t)indent * level, ' ');
        return o + "}";
      }
    }
    return "null";
  }
};

inline Obj from_json(const nlohmann::ordered_json &j) {
  if(j.is_null()) return Obj::none();
  if(j.is_boolean()) return Obj::boolean(j.get<bool>());
  if(j.is_number_integer()) return Obj::integer(j.get<long long>());
  if(j.is_number_unsigned()) return Obj::integer((long long)j.get<unsigned long long>());
  if(j.is_number_float()) return Obj::number(j.get<double>());
  if(j.is_string()) {
    const std::string &s = j.get_ref<const std::string &>();
    if(s == std::string("\0NaN", 4)) return Obj::number(std::numeric_limits<double>::quiet_NaN());
    if(s == std::string("\0Inf", 4)) return Obj::number(INFINITY);
    if(s == std::string("\0-Inf", 5)) return Obj::number(-INFINITY);
    return Obj::str(s);
  }
  if(j.is_array()) { Obj o = Obj::new_list(); for(auto &x : j) o.list.push_back(from_json(x)); return o; }
  Obj o = Obj::new_dict();
  for(auto it = j.begin(); it != j.end(); ++it) o.dict.push_back({it.key(), from_json(it.value())});
  return o;
}

// json.loads (with Python's NaN / Infinity)
inline Obj loads(const std::string &text) {
  std::string clean;
  clean.reserve(text.size());
  bool inq = false;
  for(size_t x = 0; x < text.size(); x++) {
    char c = text[x];
    if(inq) { clean += c; if(c == '\\' && x + 1 < text.size()) clean += text[++x]; else if(c == '"') inq = false; continue; }
    if(c == '"') { inq = true; clean += c; continue; }
    if(text.compare(x, 3, "NaN") == 0) { clean += "\"\\u0000NaN\""; x += 2; continue; }
    if(text.compare(x, 9, "-Infinity") == 0) { clean += "\"\\u0000-Inf\""; x += 8; continue; }
    if(text.compare(x, 8, "Infinity") == 0) { clean += "\"\\u0000Inf\""; x += 7; continue; }
    clean += c;
  }
  return from_json(nlohmann::ordered_json::parse(clean));
}

}  // namespace py
}  // namespace oca

#endif  // __OCA_PYOBJ_H__
