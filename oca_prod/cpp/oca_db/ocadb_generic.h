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
// ocadb_generic.h: OCA object classes defined by a schema (spec_classes.h, generated from oca_public's shared
// spec.py) instead of a hand-written class: the CIP run, learning, news, news learning and pattern databases. A
// GenericObject is a real persistent object of the layer (the same body, export line, JSONL import and indexes as
// the hand-written classes); its members are the schema's, in order. Header only.
// ----------------------------------------------------------- //
#ifndef __OCADB_GENERIC_H__
#define __OCADB_GENERIC_H__

#include <cmath>
#include <algorithm>
#include <string>
#include <vector>

#include "ocadb_object.h"

namespace ocadb {

struct FieldDef { const char *name; char type; };
struct SchemaDef {
  uint16_t id;
  const char *name, *database, *parent;
  std::vector<FieldDef> fields;
};

struct GenericObject : Object {
  const SchemaDef *sch;
  struct Val { int64_t i = 0; double f = 0; std::string s; std::vector<std::string> l; std::vector<double> n; Ref r; };
  std::vector<Val> vals;
  explicit GenericObject(const SchemaDef *s) : Object(s->id), sch(s), vals(s->fields.size()) {
    for(size_t k = 0; k < s->fields.size(); k++) {
      if(s->fields[k].type == 'f') vals[k].f = nan();
      if(s->fields[k].type == 'i') vals[k].i = -1;
      if(s->fields[k].type == 'b') vals[k].i = -1;
    }
  }
  const char *class_name() const override { return sch->name; }
  bool grows() const override { return true; }
  void members(Visitor &v) override {
    for(size_t k = 0; k < sch->fields.size(); k++) {
      const char *n = sch->fields[k].name;
      Val &x = vals[k];
      switch(sch->fields[k].type) {
        case 'i': v.i64(n, x.i); break;
        case 'b': v.flag(n, x.i); break;
        case 'f': v.f64(n, x.f); break;
        case 's': v.str(n, x.s); break;
        case 'l': v.strs(n, x.l); break;
        case 'n': v.f64s(n, x.n); break;
        case 'r': v.ref(n, x.r); break;
      }
    }
  }
  int field(const std::string &name) const {
    for(size_t k = 0; k < sch->fields.size(); k++) if(name == sch->fields[k].name) return (int)k;
    return -1;
  }
  // the products an object is about: its product_id, and every coin of a 'products' list (a headline names several:
  // the News DB's by-symbol index is the by_product index)
  void keys(std::vector<std::string> &p) const override {
    int k = field("product_id");
    if(k >= 0 && !vals[k].s.empty()) p.push_back(vals[k].s);
    int l = field("products");
    if(l >= 0 && sch->fields[l].type == 'l')
      for(auto &x : vals[l].l) if(!x.empty() && std::find(p.begin(), p.end(), x) == p.end()) p.push_back(x);
  }
  // A narrative from the members when the feed gave none: the class, then the members that carry a value
  std::string narrate() const override {
    std::string o = std::string(sch->name);
    int shown = 0;
    for(size_t k = 0; k < sch->fields.size() && shown < 12; k++) {
      const Val &x = vals[k];
      std::string v;
      switch(sch->fields[k].type) {
        case 'i': if(x.i >= 0) v = std::to_string(x.i); break;
        case 'b': if(x.i >= 0) v = x.i ? "yes" : "no"; break;
        case 'f': if(!std::isnan(x.f)) { char b[40]; snprintf(b, sizeof(b), "%.6g", x.f); v = b; } break;
        case 's': v = x.s.size() > 80 ? x.s.substr(0, 77) + "..." : x.s; break;
        case 'l': if(!x.l.empty()) { for(size_t j = 0; j < x.l.size() && j < 4; j++) v += (j ? ", " : "") + x.l[j]; } break;
        case 'r': v = x.r.id; break;
        default: break;
      }
      if(v.empty()) continue;
      o += (shown ? ", " : ": ") + std::string(sch->fields[k].name) + " " + v;
      shown++;
    }
    return o + ".";
  }
};

// The class table of one database from the schemas
inline ClassTable generic_table(const std::vector<SchemaDef> &all, const std::string &database) {
  ClassTable t;
  for(auto &s : all)
    if(database == s.database) {
      const SchemaDef *p = &s;
      t.rows.push_back({s.id, s.name, [p]() { return std::unique_ptr<Object>(new GenericObject(p)); }});
    }
  return t;
}

}  // namespace ocadb

#endif  // __OCADB_GENERIC_H__
