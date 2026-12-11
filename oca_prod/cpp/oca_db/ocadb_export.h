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
// ocadb_export.h: the way objects go in and out of an OCA day database (FORMAT.md):
//
//   export_day   the nightly text export of a day (the master copy, the OODB rule): one line per object in tree
//                order, "<lid> <parent lid> <Class> v=<body version> <name=value ...>", a header line and a
//                checksum line. Written once; a later export that differs is DD.v2.txt, DD.v3.txt ...
//   import_text  a day rebuilt from its export (day by day import), forward references fixed in place
//   import_jsonl a day filled from oca_public's JSONL (one JSON object per line, the same class and member
//                names: {"class": "CandleSet", "event_id": "...", "parent": "<event id>", ...members})
//   round_trip   export -> import into a scratch day -> export again; the two texts must be byte-equal
//
// Header only.
// ----------------------------------------------------------- //
#ifndef __OCADB_EXPORT_H__
#define __OCADB_EXPORT_H__

#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "gxcrc32.h"
#include "nlohmann/json.hpp"
#include "ocadb_object.h"
#include "ocadb_store.h"

namespace ocadb {

namespace fs = std::filesystem;

const std::string EXPORT_TAG = "oca-db-export";

inline std::string hex8(uint32_t v) {
  char b[12];
  snprintf(b, sizeof(b), "%08x", v);
  return b;
}

// ---- text export ----
inline std::string export_text(DayStore &st) {
  LocalIds lids;
  std::vector<std::string> lines;
  int64_t next = 0;
  std::map<int64_t, int64_t> parent_of;
  // local ids first (so a reference to a later object is written by its local id too)
  st.consistent([&]() {
    lids.clear(); lines.clear(); next = 0;
    st.walk([&](Object &o, int) { lids[o.addr] = ++next; });
    st.walk([&](Object &o, int) {
      TextWriter w(lids);
      w.body_ver = o.version();
      o.visit(w);
      auto p = lids.find(o.parent);
      std::string line = std::to_string(lids[o.addr]) + " " + std::to_string(p != lids.end() ? p->second : 0) + " " +
                         o.class_name() + " v=" + std::to_string(o.version()) + " " + w.out;
      lines.push_back(line);
    });
  });
  std::string text = "# " + EXPORT_TAG + " 1 database=" + st.database + " day=" + st.day + " objects=" +
                     std::to_string(lines.size()) + "\n";
  for(auto &l : lines) text += l + "\n";
  uint32_t crc = (uint32_t)datareel::calcCRC32(text.data(), (unsigned)text.size());
  text += "# checksum crc32=" + hex8(crc) + " lines=" + std::to_string(lines.size()) + "\n";
  return text;
}

// Writes the export under <export_root>/YYYY/MM/DD.txt; an equal file is kept, a different one goes to DD.vN.txt.
// Returns the path written or kept ("" on failure).
inline std::string export_day(DayStore &st, const std::string &export_root, std::string *why = nullptr) {
  std::string text = export_text(st);
  std::string base = export_root + "/" + st.day.substr(0, 4) + "/" + st.day.substr(5, 2) + "/" + st.day.substr(8, 2);
  std::error_code ec;
  fs::create_directories(fs::path(base).parent_path(), ec);
  for(int v = 1; v < 1000; v++) {
    std::string path = base + (v == 1 ? std::string("") : ".v" + std::to_string(v)) + ".txt";
    if(fs::exists(path)) {
      std::ifstream in(path, std::ios::binary);
      std::stringstream ss;
      ss << in.rdbuf();
      if(ss.str() == text) return path;   // already exported, the same
      continue;
    }
    std::string tmp = path + ".tmp";
    {
      std::ofstream out(tmp, std::ios::binary);
      out << text;
      if(!out) { if(why) *why = "cannot write " + tmp; return ""; }
    }
    fs::rename(tmp, path, ec);
    if(ec) { if(why) *why = "cannot rename " + tmp + ": " + ec.message(); return ""; }
    return path;
  }
  if(why) *why = "too many export versions for " + base;
  return "";
}

// ---- text import ----
// Fills an empty, open writer store from an export text. Returns "" or why it failed.
inline std::string import_text(DayStore &st, const std::string &text) {
  std::istringstream in(text);
  std::string line, last_check;
  std::map<int64_t, int64_t> addrs;           // local id -> address
  std::map<int64_t, std::string> ids;         // local id -> event id
  struct Pending { int64_t lid; std::string cls, members; int64_t addr; };
  std::vector<Pending> forward;
  std::string body;                           // the text the checksum covers
  size_t n = 0, declared = 0;
  bool header = false;
  // pass 1: event ids by local id (a reference may name a later object)
  {
    std::istringstream pre(text);
    while(std::getline(pre, line)) {
      if(line.empty() || line[0] == '#') continue;
      std::istringstream ls(line);
      int64_t lid, plid;
      std::string cls, ver;
      ls >> lid >> plid >> cls >> ver;
      std::string rest;
      std::getline(ls, rest);
      auto m = parse_members(rest);
      auto it = m.find("event_id");
      if(it == m.end()) return "line " + std::to_string(lid) + " has no event_id";
      ids[lid] = unquote(it->second);
    }
  }
  while(std::getline(in, line)) {
    if(line.rfind("# checksum ", 0) == 0) { last_check = line; break; }
    body += line + "\n";
    if(line.rfind("# " + EXPORT_TAG + " ", 0) == 0) {
      header = true;
      size_t at = line.find(" objects=");
      if(at != std::string::npos) declared = (size_t)std::stoull(line.substr(at + 9));
      continue;
    }
    if(line.empty() || line[0] == '#') continue;
    std::istringstream ls(line);
    int64_t lid = 0, plid = 0;
    std::string cls, ver;
    ls >> lid >> plid >> cls >> ver;
    std::string members;
    std::getline(ls, members);
    if(!members.empty() && members[0] == ' ') members.erase(0, 1);
    int id = st.table().id_of(cls);
    if(!id) return "line " + std::to_string(lid) + ": unknown class " + cls;
    std::unique_ptr<Object> o = st.table().make(id);
    try {
      TextReader r(members, addrs, ids);
      o->visit(r);
      o->body_ver = (uint16_t)r.seen;
      if(ver.rfind("v=", 0) == 0) o->body_ver = (uint16_t)std::stoi(ver.substr(2));
      int64_t parent = plid ? addrs[plid] : 0;
      if(plid && !parent) return "line " + std::to_string(lid) + ": its parent " + std::to_string(plid) + " is not before it";
      std::string narrative = o->narrative;
      int64_t at = st.append(*o, parent);
      if(!at) return "line " + std::to_string(lid) + ": the object would not write";
      if(o->narrative != narrative) { o->narrative = narrative; st.rewrite(*o, true); }   // keep the export's words
      if(!plid) st.set_root(at);
      addrs[lid] = at;
      if(r.forward) forward.push_back({lid, cls, members, at});
    } catch(const std::exception &e) {
      return "line " + std::to_string(lid) + ": " + e.what();
    }
    n++;
  }
  if(!header) return "no export header";
  if(n != declared) return "the header says " + std::to_string(declared) + " objects, the file has " + std::to_string(n);
  if(last_check.empty()) return "no checksum line (a cut export?)";
  uint32_t crc = (uint32_t)datareel::calcCRC32(body.data(), (unsigned)body.size());
  if(last_check.find("crc32=" + hex8(crc)) == std::string::npos) return "checksum mismatch";
  for(auto &f : forward) {                    // references to later objects: their addresses now
    std::unique_ptr<Object> o = st.read(f.addr);
    if(!o) return "forward reference fix: object " + std::to_string(f.lid) + " unreadable";
    TextReader r(f.members, addrs, ids);
    std::string narrative = o->narrative;
    o->visit(r);
    o->narrative = narrative;
    if(!st.rewrite(*o, false)) return "forward reference fix: object " + std::to_string(f.lid) + " outgrew its space";
  }
  st.commit_batch();
  return "";
}

// ---- Python's JSON ----
// Python's json.dumps(allow_nan=True) writes NaN, Infinity and -Infinity, which strict JSON has not: they are read
// as null (a NaN member) before nlohmann parses the line
inline std::string py_json_clean(const std::string &line) {
  std::string out;
  out.reserve(line.size());
  bool inq = false;
  for(size_t i = 0; i < line.size(); i++) {
    char c = line[i];
    if(inq) {
      out += c;
      if(c == '\\' && i + 1 < line.size()) out += line[++i];
      else if(c == '"') inq = false;
      continue;
    }
    if(c == '"') { inq = true; out += c; continue; }
    if(line.compare(i, 3, "NaN") == 0) { out += "null"; i += 2; continue; }
    if(line.compare(i, 8, "Infinity") == 0) { out += "null"; i += 7; continue; }
    if(line.compare(i, 9, "-Infinity") == 0) { out += "null"; i += 8; continue; }
    out += c;
  }
  return out;
}

inline nlohmann::json py_json_parse(const std::string &line) { return nlohmann::json::parse(py_json_clean(line)); }

// "2026-11-18T12:00:00Z" (or with fractional seconds / +00:00) -> Unix seconds; false when it is not that
inline bool parse_utc_iso(const std::string &s, int64_t &out) {
  int y, mo, d, h, mi, se;
  if(sscanf(s.c_str(), "%4d-%2d-%2dT%2d:%2d:%2d", &y, &mo, &d, &h, &mi, &se) != 6) return false;
  int64_t days = 0;
  {
    int yy = y - (mo <= 2);
    int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    unsigned yoe = (unsigned)(yy - era * 400);
    unsigned doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    days = era * 146097 + (int64_t)doe - 719468;
  }
  out = days * 86400 + h * 3600 + mi * 60 + se;
  return true;
}

// ---- JSONL import (oca_public's day files) ----
// Members by name from one JSON object; a member the line does not have keeps its default (a number NaN when it is
// f64: "not available, not 0"), a null number is NaN, a reference is the target's event id
struct JsonReader : Visitor {
  const nlohmann::json &j;
  const std::map<std::string, int64_t> &addrs;   // event id -> address in this day
  std::vector<std::string> unknown_refs;
  std::set<std::string> used;
  JsonReader(const nlohmann::json &x, const std::map<std::string, int64_t> &a) : j(x), addrs(a) {}
  const nlohmann::json *get(const char *n) {
    used.insert(n);
    auto it = j.find(n);
    return it == j.end() ? nullptr : &*it;
  }
  void i64(const char *n, int64_t &v) override {
    auto x = get(n);
    if(x && x->is_string() && std::string(n) == "node") { v = node_id(x->get<std::string>()); return; }   // oca_public writes the node name
    if(x && x->is_number()) v = x->is_number_integer() ? x->get<int64_t>() : (int64_t)std::llround(x->get<double>());
    else if(x && x->is_boolean()) v = x->get<bool>() ? 1 : 0;
  }
  void flag(const char *n, int64_t &v) override {
    auto x = get(n);
    if(!x || x->is_null()) { v = -1; return; }
    if(x->is_boolean()) v = x->get<bool>() ? 1 : 0;
    else if(x->is_number()) v = x->get<int64_t>() ? 1 : 0;
  }
  void f64(const char *n, double &v) override {
    auto x = get(n);
    if(!x || x->is_null()) { v = nan(); return; }
    if(x->is_number()) v = x->get<double>();
    else if(x->is_string()) v = std::strtod(x->get<std::string>().c_str(), nullptr);
  }
  void str(const char *n, std::string &v) override {
    auto x = get(n);
    if(x && x->is_string()) v = x->get<std::string>();
    else if(x && !x->is_null()) v = x->dump();
  }
  void strs(const char *n, std::vector<std::string> &v) override {
    auto x = get(n);
    v.clear();
    if(x && x->is_array())
      for(auto &e : *x) v.push_back(e.is_string() ? e.get<std::string>() : e.dump());
  }
  void ref(const char *n, Ref &v) override {
    auto x = get(n);
    v = Ref();
    if(!x || !x->is_string() || x->get<std::string>().empty()) return;
    v.id = x->get<std::string>();
    auto it = addrs.find(v.id);
    if(it != addrs.end()) v.addr = it->second;
  }
  void f64s(const char *n, std::vector<double> &v) override {
    auto x = get(n);
    v.clear();
    if(x && x->is_array())
      for(auto &e : *x) v.push_back(e.is_number() ? e.get<double>() : nan());
  }
  bool since(int ver, const char *name) override { (void)ver; return j.contains(name); }
};

struct JsonlResult {
  size_t lines = 0, objects = 0, skipped = 0;
  std::vector<std::string> errors;      // the first 20
};

// Appends every line of a JSONL file to an open writer store: the first object with no parent becomes the root;
// an object whose event id is already in the day is skipped (an import can be run again). A key that is not a
// member of its class is an error (names must match oca_prod's classes exactly).
inline JsonlResult import_jsonl(DayStore &st, std::istream &in, const std::string &src_name = "") {
  JsonlResult r;
  std::map<std::string, int64_t> addrs;
  std::string line;
  int64_t off = 0;
  while(std::getline(in, line)) {
    int64_t here = off;
    off += (int64_t)line.size() + 1;
    if(line.empty()) continue;
    r.lines++;
    auto err = [&](const std::string &e) {
      if(r.errors.size() < 20) r.errors.push_back("line " + std::to_string(r.lines) + ": " + e);
    };
    nlohmann::json j;
    try { j = py_json_parse(line); } catch(const std::exception &e) { err(std::string("not JSON: ") + e.what()); continue; }
    if(!j.is_object() || !j.contains("class") || !j["class"].is_string()) { err("no \"class\""); continue; }
    std::string cls = j["class"].get<std::string>();
    int id = st.table().id_of(cls);
    if(!id) { err("unknown class " + cls); continue; }
    std::unique_ptr<Object> o = st.table().make(id);
    JsonReader jr(j, addrs);
    o->visit(jr);
    if(o->event_id.empty()) { err(cls + " has no event_id"); continue; }
    std::vector<std::string> extra;
    for(auto it = j.begin(); it != j.end(); ++it)
      if(it.key() != "class" && it.key() != "parent" && !jr.used.count(it.key())) extra.push_back(it.key());
    if(!extra.empty()) {
      std::string e = cls + " " + o->event_id + ": not members of " + cls + ":";
      for(auto &x : extra) e += " " + x;
      err(e);
      continue;
    }
    if(st.find(o->event_id)) { r.skipped++; addrs[o->event_id] = st.find(o->event_id); continue; }
    int64_t parent = 0;
    if(j.contains("parent") && j["parent"].is_string() && !j["parent"].get<std::string>().empty()) {
      std::string pid = j["parent"].get<std::string>();
      auto it = addrs.find(pid);
      parent = it != addrs.end() ? it->second : st.find(pid);
      if(!parent) { err(o->event_id + ": its parent " + pid + " is not in the day before it"); continue; }
    } else if(st.root()) {
      parent = st.root();                       // a second top-level object hangs under the day's root
    }
    if(o->src.empty()) { o->src = src_name; o->src_off = here; }
    int64_t at = st.append(*o, parent);
    if(!at) { err(o->event_id + ": the object would not write"); continue; }
    if(!parent) st.set_root(at);
    addrs[o->event_id] = at;
    r.objects++;
  }
  st.commit_batch();
  return r;
}

// ---- round trip: export, import into a scratch day, export again ----
inline std::string round_trip(DayStore &st, const std::string &scratch_dir) {
  std::string a = export_text(st);
  std::error_code ec;
  fs::remove_all(scratch_dir, ec);
  DayStore copy(st.table());
  copy.database = st.database;
  if(!copy.open(scratch_dir, st.day, true)) return "the scratch day will not open";
  std::string why = import_text(copy, a);
  if(!why.empty()) { copy.close(); fs::remove_all(scratch_dir, ec); return "import: " + why; }
  std::string b = export_text(copy);
  copy.close();
  fs::remove_all(scratch_dir, ec);
  if(a != b) {
    size_t i = 0;
    while(i < a.size() && i < b.size() && a[i] == b[i]) i++;
    return "the second export differs at byte " + std::to_string(i);
  }
  return "";
}

}  // namespace ocadb

#endif  // __OCADB_EXPORT_H__
