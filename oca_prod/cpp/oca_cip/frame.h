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
// frame.h: tables written as pandas writes them, so the CSV files are byte-equal to oca_public's:
//
//   columns_of(rows)   DataFrame(list of dicts) column order: every key in the order it is first seen
//   to_csv(rows, cols) DataFrame.to_csv(index=False, lineterminator='\n'): each column's dtype as pandas infers
//                      it (ints; ints with a None or a float -> float64, so 3 is written 3.0; bools; anything with a
//                      string -> object), floats as repr, a missing value as empty, csv's minimal quoting
//   np_round(x, d)     numpy's round (DataFrame.round): rint(x * 10**d) / 10**d
//   json_dumps(v, 2)   json.dumps(value, indent=2) of a small tree (dicts keep their order)
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_CIP_FRAME_H__
#define __OCA_CIP_FRAME_H__

#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "py_json.h"

namespace oca {
namespace cip {

using py::Row;
using py::Value;

inline std::vector<std::string> columns_of(const std::vector<Row> &rows) {
  std::vector<std::string> cols;
  std::set<std::string> seen;
  for(auto &r : rows) for(auto &kv : r.kv) if(seen.insert(kv.first).second) cols.push_back(kv.first);
  return cols;
}

inline std::string csv_field(const std::string &s) {
  bool q = s.find_first_of(",\"\n\r") != std::string::npos;
  if(!q) return s;
  std::string o = "\"";
  for(char c : s) { if(c == '"') o += "\"\""; else o += c; }
  return o + "\"";
}

// The text pandas writes for one cell of a column of the given kind
enum ColKind { K_INT, K_FLOAT, K_BOOL, K_OBJECT };

inline ColKind column_kind(const std::vector<Row> &rows, const std::string &col) {
  bool any_int = false, any_float = false, any_bool = false, any_str = false, any_null = false;
  for(auto &r : rows) {
    const Value *v = r.get(col);
    if(!v || v->kind == Value::NUL) { any_null = true; continue; }
    switch(v->kind) {
      case Value::INT: any_int = true; break;
      case Value::FLOAT: any_float = true; break;
      case Value::BOOL: any_bool = true; break;
      case Value::STR: any_str = true; break;
      default: break;
    }
  }
  if(any_str) return K_OBJECT;
  if(any_bool) return (any_int || any_float || any_null) ? K_OBJECT : K_BOOL;
  if(any_float) return K_FLOAT;
  if(any_int) return any_null ? K_FLOAT : K_INT;
  return K_OBJECT;      // nothing but missing values
}

inline std::string cell(const Value *v, ColKind k) {
  if(!v || v->kind == Value::NUL) return "";
  if(v->kind == Value::FLOAT && std::isnan(v->f)) return "";
  switch(k) {
    case K_INT: return std::to_string(v->i);
    case K_FLOAT: return py::repr(v->as_float());
    case K_BOOL: return v->b ? "True" : "False";
    case K_OBJECT:
      switch(v->kind) {
        case Value::INT: return std::to_string(v->i);
        case Value::FLOAT: return py::repr(v->f);
        case Value::BOOL: return v->b ? "True" : "False";
        case Value::STR: return v->s;
        default: return "";
      }
  }
  return "";
}

inline std::string to_csv(const std::vector<Row> &rows, const std::vector<std::string> &cols) {
  std::string out;
  for(size_t i = 0; i < cols.size(); i++) out += (i ? "," : "") + csv_field(cols[i]);
  out += "\n";
  std::vector<ColKind> kinds;
  for(auto &c : cols) kinds.push_back(column_kind(rows, c));
  for(auto &r : rows) {
    std::string line;
    for(size_t i = 0; i < cols.size(); i++) {
      std::string c = cell(r.get(cols[i]), kinds[i]);
      line += (i ? "," : "") + csv_field(c);
    }
    // csv writes a lone empty field as "" so the row is not blank
    if(cols.size() == 1 && line.empty()) line = "\"\"";
    out += line + "\n";
  }
  return out;
}

inline double np_round(double x, int d) {
  if(!std::isfinite(x)) return x;
  double p = std::pow(10.0, d);
  return std::nearbyint(x * p) / p;
}

// ---- json.dumps(indent=2) of a small tree ----
struct J {
  enum Kind { VAL, LIST, DICT } kind = VAL;
  Value v;
  std::vector<J> items;
  std::vector<std::pair<std::string, J>> keys;
  static J val(const Value &x) { J j; j.v = x; return j; }
  static J list() { J j; j.kind = LIST; return j; }
  static J dict() { J j; j.kind = DICT; return j; }
  J &set(const std::string &k, const J &x) {
    for(auto &p : keys) if(p.first == k) { p.second = x; return p.second; }
    keys.push_back({k, x});
    return keys.back().second;
  }
  J &push(const J &x) { items.push_back(x); return items.back(); }
};

// clean_for_json: NaN and infinity -> null (recursively)
inline J clean(const J &j) {
  J o = j;
  if(o.kind == J::VAL && o.v.kind == Value::FLOAT && !std::isfinite(o.v.f)) o.v = Value::null();
  for(auto &i : o.items) i = clean(i);
  for(auto &p : o.keys) p.second = clean(p.second);
  return o;
}

inline void dump_into(const J &j, int indent, int level, std::string &out) {
  std::string pad((size_t)indent * (level + 1), ' '), end((size_t)indent * level, ' ');
  if(j.kind == J::VAL) { out += j.v.dump(); return; }
  if(j.kind == J::LIST) {
    if(j.items.empty()) { out += "[]"; return; }
    out += "[\n";
    for(size_t i = 0; i < j.items.size(); i++) {
      out += pad;
      dump_into(j.items[i], indent, level + 1, out);
      out += i + 1 < j.items.size() ? ",\n" : "\n";
    }
    out += end + "]";
    return;
  }
  if(j.keys.empty()) { out += "{}"; return; }
  out += "{\n";
  for(size_t i = 0; i < j.keys.size(); i++) {
    out += pad + py::quote(j.keys[i].first) + ": ";
    dump_into(j.keys[i].second, indent, level + 1, out);
    out += i + 1 < j.keys.size() ? ",\n" : "\n";
  }
  out += end + "}";
}

inline std::string json_dumps(const J &j, int indent = 2) {
  std::string out;
  dump_into(j, indent, 0, out);
  return out;
}

}  // namespace cip
}  // namespace oca

#endif  // __OCA_CIP_FRAME_H__
