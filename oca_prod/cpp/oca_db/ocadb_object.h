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
// ocadb_object.h: the OCA object database layer's objects (FORMAT.md). Every class of every OCA database (market,
// CIP run, learning, news, patterns, forecast, regression) is a DataReel persistent object: it derives from
// gxPersistent and is stored in a day's POD by its own Write / Read / Find / ObjectLength under a gxObjectHeader
// (class id, object id = the day's sequence). Its typed members are listed once (members), and that one list
// serves the binary body, the nightly text export line, its import, and the JSONL import from oca_public.
//
// Ported from osa_prod's news object layer (cpp/osa_news_db/news_objects.h), the design every OSA database shares,
// made generic: a database names its classes in a ClassTable instead of one switch. Header only.
// ----------------------------------------------------------- //
#ifndef __OCADB_OBJECT_H__
#define __OCADB_OBJECT_H__

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "gpersist.h"
#include "pod.h"

namespace ocadb {

struct Ref {
  int64_t addr = 0;
  std::string id;
  bool empty() const { return id.empty(); }
};

// The member visitor: binary write / read, text export / import
struct Visitor {
  virtual ~Visitor() {}
  virtual void i64(const char *name, int64_t &v) = 0;
  virtual void f64(const char *name, double &v) = 0;
  virtual void str(const char *name, std::string &v) = 0;
  virtual void strs(const char *name, std::vector<std::string> &v) = 0;
  virtual void ref(const char *name, Ref &v) = 0;
  virtual void f64s(const char *name, std::vector<double> &v) = 0;     // numbers (NaN = no value)
  virtual void flag(const char *name, int64_t &v) { i64(name, v); }    // a yes / no member (0 / 1; -1 = not set)
  // A member added in a later body version of its class (Object::latest_version): `if(v.since(2, "name")) v.x(...)`.
  // The binary writer / reader and the export writer visit it when the object's body version (body_ver) is that
  // version or later; the export reader when the line has the member (it then notes the version in body_ver). So an
  // object read from an older body or an older export line is written back exactly as it was, and an older
  // reader's days still read. Classes that never add a member never call it.
  int body_ver = 1;
  virtual bool since(int ver, const char *name) { (void)name; return body_ver >= ver; }
};

struct Object : public datareel::gxPersistent {
  uint16_t cls = 0;
  std::string event_id;       // the stable id: <database>:<day>:... (FORMAT.md)
  int64_t time_us = 0;        // the event time, UTC microseconds
  int64_t node = 0;           // the writing node (a hash of OCA_NODE), 1-255
  std::string src;            // the source: file name under its root and the line's byte offset (-1 = none)
  int64_t src_off = -1;
  std::string narrative;      // plain words, built from the members by the class (narrate)
  // structural, kept in the object's ObjLinks (after its gxObjectHeader, not in the body): the day file address,
  // the parent and the child / sibling chain the tree is walked by; seq = the gxObjectHeader's object id
  int64_t addr = 0, parent = 0, next = 0, first_child = 0, last_child = 0;
  uint64_t seq = 0;
  uint32_t body_cap = 0;      // the body space reserved on disk (Write sets it; Read reads it)
  // The body version of this object: 0 = its class's current one (latest_version, a new object); a body or an export
  // line of an older version keeps that version, so it is written back the same (Visitor::since)
  uint16_t body_ver = 0;
  virtual uint16_t latest_version() const { return 1; }
  uint16_t version() const { return body_ver ? body_ver : latest_version(); }

  explicit Object(uint16_t c) : cls(c) { objectaddress = 0; }
  // gxPersistent can't be copied; an Object copies its members and stays bound to the same POD
  Object(const Object &o) : datareel::gxPersistent() { assign(o); }
  Object &operator=(const Object &o) { if(this != &o) assign(o); return *this; }
  virtual ~Object() {}
  virtual void members(Visitor &v) = 0;
  virtual int64_t capacity() const { return 0; }      // >0: body space reserved so the object can be rewritten in place
  virtual bool grows() const { return false; }       // true: a quarter more than its body, plus 512 bytes, reserved
  // The finder keys the class is indexed under (by_product product_ids): the store uses them when the
  // writer names none (an import makes the same indexes as the writer did)
  virtual void keys(std::vector<std::string> &products) const { (void)products; }
  // The plain-words narrative of the members (the OODB rule: every object says what it is in words)
  virtual std::string narrate() const { return ""; }
  virtual const char *class_name() const = 0;
  void common(Visitor &v) {
    v.str("event_id", event_id); v.i64("time_us", time_us); v.i64("node", node);
    v.str("src", src); v.i64("src_off", src_off);
  }
  void visit(Visitor &v) { common(v); members(v); v.str("narrative", narrative); }

  // ---- the persistent object (gxPersistent; defined in ocadb_store.h) ----
  void Bind(datareel::POD *db) { Connect(db); }
  datareel::gxDatabaseError Write() override;           // a new object at a new address (Alloc)
  datareel::gxDatabaseError Read(datareel::FAU object_address) override;
  int Find() override;                                  // by its event id (the by_event index): 1 = stored
  int Delete() override;                                // never used by the writer (days are append only)
  __UWORD__ ObjectLength() override;                    // gxObjectHeader + ObjLinks + the reserved body
  bool Rewrite(bool quiet = false);                     // the body again in place (it must fit body_cap)

private:
  void assign(const Object &o) {
    cls = o.cls; event_id = o.event_id; time_us = o.time_us; node = o.node; src = o.src; src_off = o.src_off;
    narrative = o.narrative; addr = o.addr; parent = o.parent; next = o.next; first_child = o.first_child;
    last_child = o.last_child; seq = o.seq; body_cap = o.body_cap; body_ver = o.body_ver;
    pod = o.pod; objectaddress = o.objectaddress;
  }
};

// A database's classes: id -> name and factory (ids are never reused; FORMAT.md lists every database's range)
struct ClassTable {
  struct Row { uint16_t id; std::string name; std::function<std::unique_ptr<Object>()> make; };
  std::vector<Row> rows;
  template <class T> void add() {
    T probe;
    rows.push_back({probe.cls, probe.class_name(), []() { return std::unique_ptr<Object>(new T()); }});
  }
  std::unique_ptr<Object> make(int id) const {
    for(auto &r : rows) if(r.id == id) return r.make();
    return nullptr;
  }
  int id_of(const std::string &name) const {
    for(auto &r : rows) if(r.name == name) return r.id;
    return 0;
  }
  const char *name_of(int id) const {
    for(auto &r : rows) if(r.id == id) return r.name.c_str();
    return "";
  }
};

inline double nan() { return std::numeric_limits<double>::quiet_NaN(); }

// ----------------------------------------------------------- //
// The binary body: little endian, a body version, then the members
// in visiting order (i64 / f64: 8 bytes; a string: u32 length + bytes;
// a list: u32 count + strings; a reference: i64 address + string id)
// ----------------------------------------------------------- //
const uint16_t BODY_VERSION = 1;          // the first body version (a class with later members: latest_version)

struct BinWriter : Visitor {
  std::string out;
  void put(const void *p, size_t n) { out.append((const char *)p, n); }
  void u32(uint32_t v) { put(&v, 4); }
  void i64(const char *, int64_t &v) override { put(&v, 8); }
  void f64(const char *, double &v) override { put(&v, 8); }
  void str(const char *, std::string &v) override { u32((uint32_t)v.size()); put(v.data(), v.size()); }
  void strs(const char *n, std::vector<std::string> &v) override { u32((uint32_t)v.size()); for(auto &s : v) str(n, s); }
  void ref(const char *n, Ref &v) override { i64(n, v.addr); str(n, v.id); }
  void f64s(const char *n, std::vector<double> &v) override { u32((uint32_t)v.size()); for(auto &x : v) f64(n, x); }
};

struct BinReader : Visitor {
  const std::string &in;
  size_t pos = 0;
  explicit BinReader(const std::string &s) : in(s) {}
  void get(void *p, size_t n) {
    if(pos + n > in.size()) throw std::runtime_error("object body is short");
    memcpy(p, in.data() + pos, n); pos += n;
  }
  uint32_t u32() { uint32_t v; get(&v, 4); return v; }
  void i64(const char *, int64_t &v) override { get(&v, 8); }
  void f64(const char *, double &v) override { get(&v, 8); }
  void str(const char *, std::string &v) override {
    uint32_t n = u32();
    if(pos + n > in.size()) throw std::runtime_error("object string is short");
    v.assign(in.data() + pos, n); pos += n;
  }
  void strs(const char *n, std::vector<std::string> &v) override {
    uint32_t c = u32();
    if(c > in.size()) throw std::runtime_error("object list is too long");
    v.resize(c); for(auto &s : v) str(n, s);
  }
  void ref(const char *n, Ref &v) override { i64(n, v.addr); str(n, v.id); }
  void f64s(const char *n, std::vector<double> &v) override {
    uint32_t c = u32();
    if((size_t)c * 8 > in.size()) throw std::runtime_error("object number list is too long");
    v.resize(c); for(auto &x : v) f64(n, x);
  }
};

inline std::string encode(Object &o) {
  BinWriter w;
  uint16_t ver = o.version();
  w.body_ver = ver;
  w.put(&ver, 2);
  o.visit(w);
  return w.out;
}

inline void decode(Object &o, const std::string &body) {
  BinReader r(body);
  uint16_t ver;
  r.get(&ver, 2);
  if(ver < BODY_VERSION || ver > o.latest_version()) throw std::runtime_error("object body version " + std::to_string(ver));
  r.body_ver = ver;
  o.visit(r);
  o.body_ver = ver;
}

// ----------------------------------------------------------- //
// The export line's members: name=value separated by spaces; a string
// is quoted ("...", with \\ \" \t \n \r escaped), a list is [..] of
// quoted strings, a number is bare (doubles with 17 significant
// digits so a round trip is exact), a reference is a local id (a
// number) or @<event id>, or - when empty.
// ----------------------------------------------------------- //
inline std::string quote(const std::string &s) {
  std::string o = "\"";
  for(char c : s) {
    switch(c) {
      case '\\': o += "\\\\"; break; case '"': o += "\\\""; break; case '\t': o += "\\t"; break;
      case '\n': o += "\\n"; break; case '\r': o += "\\r"; break; default: o += c;
    }
  }
  return o + "\"";
}

inline std::string fmt_double(double v) {
  char b[40];
  snprintf(b, sizeof(b), "%.17g", v);
  return b;
}

// addr -> local id inside the day being exported (a reference to an address not there is written as @id)
using LocalIds = std::map<int64_t, int64_t>;

struct TextWriter : Visitor {
  std::string out;
  const LocalIds &lids;
  explicit TextWriter(const LocalIds &l) : lids(l) {}
  void add(const char *n, const std::string &v) { if(!out.empty()) out += ' '; out += n; out += '='; out += v; }
  void i64(const char *n, int64_t &v) override { add(n, std::to_string(v)); }
  void f64(const char *n, double &v) override { add(n, fmt_double(v)); }
  void str(const char *n, std::string &v) override { add(n, quote(v)); }
  void strs(const char *n, std::vector<std::string> &v) override {
    std::string s = "[";
    for(size_t i = 0; i < v.size(); i++) { if(i) s += ','; s += quote(v[i]); }
    add(n, s + "]");
  }
  void ref(const char *n, Ref &v) override {
    if(v.empty()) { add(n, "-"); return; }
    auto it = v.addr ? lids.find(v.addr) : lids.end();
    add(n, it != lids.end() ? std::to_string(it->second) : "@" + v.id);
  }
  void f64s(const char *n, std::vector<double> &v) override {
    std::string s = "[";
    for(size_t i = 0; i < v.size(); i++) { if(i) s += ','; s += fmt_double(v[i]); }
    add(n, s + "]");
  }
};

// Parses an export members field into name -> raw token
inline std::map<std::string, std::string> parse_members(const std::string &s) {
  std::map<std::string, std::string> out;
  size_t i = 0;
  while(i < s.size()) {
    while(i < s.size() && s[i] == ' ') i++;
    size_t eq = s.find('=', i);
    if(eq == std::string::npos) break;
    std::string name = s.substr(i, eq - i);
    size_t j = eq + 1;
    int depth = 0;
    bool inq = false;
    for(; j < s.size(); j++) {
      char c = s[j];
      if(inq) { if(c == '\\') j++; else if(c == '"') inq = false; continue; }
      if(c == '"') inq = true;
      else if(c == '[') depth++;
      else if(c == ']') depth--;
      else if(c == ' ' && depth == 0) break;
    }
    out[name] = s.substr(eq + 1, j - eq - 1);
    i = j;
  }
  return out;
}

inline std::string unquote(const std::string &t) {
  if(t.size() < 2 || t.front() != '"' || t.back() != '"') throw std::runtime_error("not a quoted string: " + t);
  std::string o;
  for(size_t i = 1; i + 1 < t.size(); i++) {
    char c = t[i];
    if(c != '\\') { o += c; continue; }
    char n = t[++i];
    o += n == 't' ? '\t' : n == 'n' ? '\n' : n == 'r' ? '\r' : n;
  }
  return o;
}

// Import: members from an export line; references by local id are resolved through `addrs` (local id -> new address
// in the database being built), and keep their event id from `ids` (local id -> event id)
struct TextReader : Visitor {
  std::map<std::string, std::string> m;
  const std::map<int64_t, int64_t> &addrs;
  const std::map<int64_t, std::string> &ids;
  TextReader(const std::string &members, const std::map<int64_t, int64_t> &a, const std::map<int64_t, std::string> &i)
    : m(parse_members(members)), addrs(a), ids(i) {}
  const std::string &tok(const char *n) {
    auto it = m.find(n);
    if(it == m.end()) throw std::runtime_error(std::string("member ") + n + " is missing");
    return it->second;
  }
  void i64(const char *n, int64_t &v) override { v = std::stoll(tok(n)); }
  void f64(const char *n, double &v) override { v = std::strtod(tok(n).c_str(), nullptr); }
  void str(const char *n, std::string &v) override { v = unquote(tok(n)); }
  void strs(const char *n, std::vector<std::string> &v) override {
    const std::string &t = tok(n);
    v.clear();
    if(t.size() < 2 || t.front() != '[' || t.back() != ']') throw std::runtime_error(std::string("not a list: ") + n);
    size_t i = 1;
    while(i < t.size() - 1) {
      size_t j = i + 1;
      for(; j < t.size() - 1; j++) { if(t[j] == '\\') j++; else if(t[j] == '"') break; }
      v.push_back(unquote(t.substr(i, j - i + 1)));
      i = j + 1;
      if(i < t.size() - 1 && t[i] == ',') i++;
    }
  }
  void ref(const char *n, Ref &v) override {
    const std::string &t = tok(n);
    v = Ref();
    if(t == "-") return;
    if(!t.empty() && t[0] == '@') { v.id = t.substr(1); return; }
    int64_t lid = std::stoll(t);
    auto i = ids.find(lid);
    if(i == ids.end()) throw std::runtime_error(std::string("reference to an unknown local id: ") + t);
    auto a = addrs.find(lid);
    v.id = i->second;
    if(a != addrs.end()) v.addr = a->second;
    else forward = true;                   // an object later in the file: its address is set in a second pass
  }
  void f64s(const char *n, std::vector<double> &v) override {
    const std::string &t = tok(n);
    v.clear();
    if(t.size() < 2 || t.front() != '[' || t.back() != ']') throw std::runtime_error(std::string("not a list: ") + n);
    size_t i = 1;
    while(i < t.size() - 1) {
      size_t j = t.find(',', i);
      if(j == std::string::npos || j > t.size() - 1) j = t.size() - 1;
      v.push_back(std::strtod(t.substr(i, j - i).c_str(), nullptr));
      i = j + 1;
    }
  }
  // a later member is read when the line has it (an older export line: the member's default, and the older version)
  bool since(int ver, const char *name) override {
    if(!m.count(name)) return false;
    if(ver > seen) seen = ver;
    return true;
  }
  int seen = BODY_VERSION;                 // the body version the line's members show (the object's body_ver after it)
  bool forward = false;
};

} // namespace ocadb

#endif  // __OCADB_OBJECT_H__
