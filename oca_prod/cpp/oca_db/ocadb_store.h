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
// ocadb_store.h: one day of an OCA object database (FORMAT.md), <root>/YYYY/MM/DD/:
//
//   objects.gxd     the day's POD data file (DataReel 7.4 gxDatabase): the persistent objects (ocadb_object.h),
//                   each a gxObjectHeader (class id, object id = sequence), its ObjLinks (the tree, the body's
//                   CRC, length and reserved capacity), then the typed body. The static area holds the DayHead.
//   by_event.btx    POD index 0: event id (FNV-64) -> object
//   by_product.btx  POD index 1: product_id (BTC-USD) + time -> the objects about it; subject = class id
//   by_class.btx    POD index 2: class id + time -> every object of the class
//   commit.bin      the seqlock commit block the readers check (a mirror of the DayHead, moved after each commit)
//   day.jnl         the write-ahead journal (gxdJournal over the data file and the three index files; one batch =
//                   one transaction; replayed at the writer's next open)
//
// The objects form a tree: each holds its parent, its first and last child and its next sibling; a child is linked
// by 8-byte writes in place. Seqlock: a batch makes the commit generation odd before its first write and even at
// its commit; a reader skips an odd generation and reads again when it changed during its walk.
//
// Ported from osa_prod's news store (cpp/osa_news_db/news_store.h) without its replication parts: database
// replication is off for OCA (owner 11/18) and is designed again on the OCA AWS server. Header only.
// ----------------------------------------------------------- //
#ifndef __OCADB_STORE_H__
#define __OCADB_STORE_H__

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "gpersist.h"
#include "gxbtree.h"
#include "gxcrc32.h"
#include "gxdbase.h"
#include "gxdjrnl.h"
#include "pod.h"

#include "ocadb_object.h"
#include "ocadb_platform.h"

namespace ocadb {

const uint32_t COMMIT_MAGIC = 0x434E434F;   // 'OCNC'
const uint32_t LINKS_MAGIC = 0x4F4E434F;    // 'OCNO'
const uint32_t HEAD_MAGIC = 0x484E434F;     // 'OCNH'
const uint32_t DB_VERSION = 2;              // 2: the byte-sortable index key (11/20); a version 1 day is rebuilt from its export
const size_t PRODUCT_KEY_MAX = 16;          // a longer product_id gets no finder key (logged once, never truncated)

#pragma pack(push, 1)
// After each object's gxObjectHeader: the tree and the body's check
struct ObjLinks {                 // 56 bytes, little endian
  uint32_t magic;                 // LINKS_MAGIC
  uint16_t version;               // the body version
  uint8_t node;                   // the writing node
  uint8_t pad;
  uint32_t crc32;                 // of the body
  uint32_t body_len;
  uint32_t body_cap;              // the space reserved for the body (>= body_len)
  uint32_t pad2;
  int64_t parent, next, first_child, last_child;   // the tree (addresses in this day's objects.gxd)
};

// The data file's static area: what the committed batches hold (journaled with them)
struct DayHead {
  uint32_t magic;                 // HEAD_MAGIC
  uint32_t version;
  uint64_t objects, last_seq;
  int64_t root;
  char day[12];
  char database[24];              // the database name (market, cip, learning ...)
};

struct DayCommit {                // commit.bin (4096 bytes mapped; this struct at its start)
  uint32_t magic;                 // COMMIT_MAGIC
  uint32_t version;
  volatile uint64_t generation;   // odd while the writer changes the files, even when they are consistent
  uint64_t objects;               // committed objects
  uint64_t last_seq;
  int64_t gxd_eof;
  int64_t heartbeat_us;
  int32_t writer_pid;
  char day[12];
  int64_t root;                   // the day's root object
};

// One key layout for every index (48 bytes): a 16-byte prefix compared as bytes, then the time, then the sequence
struct KeyData {
  uint8_t prefix[16];
  int64_t event_us;
  uint64_t seq;
  int64_t fau;                    // the object's address (not compared)
  uint8_t subject;                // by_product: the class id
  uint8_t pad[7];
};
#pragma pack(pop)

static_assert(sizeof(ObjLinks) == 56, "ObjLinks must be 56 bytes");
static_assert(sizeof(KeyData) == 48, "KeyData must be 48 bytes");
const int64_t OBJ_HEAD = (int64_t)sizeof(datareel::gxObjectHeader);
const int64_t OFF_NEXT = OBJ_HEAD + offsetof(ObjLinks, next);
const int64_t OFF_FIRST = OBJ_HEAD + offsetof(ObjLinks, first_child);
const int64_t OFF_LAST = OBJ_HEAD + offsetof(ObjLinks, last_child);
const datareel::FAU_t STATIC_SIZE = 512;   // the DayHead's static area

// The key as stored (DB_VERSION 2, personal 11/20: DataReel 7.5's Python BTree layout, so Python can write the indexes):
// 40 bytes compared as bytes, then the object's address as an unsigned 8-byte value compared as a number:
//   [0,16) prefix | [16,24) event_us big endian, sign bit flipped | [24,32) seq big endian | [32] subject | [33,40) 0
//   | [40,48) fau little endian
const size_t KEY_BYTES = 40;
inline void put_be(uint8_t *p, uint64_t v) { for(int b = 0; b < 8; b++) p[b] = (uint8_t)(v >> (56 - 8 * b)); }
inline uint64_t get_be(const uint8_t *p) { uint64_t v = 0; for(int b = 0; b < 8; b++) v = (v << 8) | p[b]; return v; }

class IxKey : public datareel::DatabaseKeyB {
public:
  IxKey() : datareel::DatabaseKeyB(raw) { memset(raw, 0, sizeof(raw)); }
  explicit IxKey(const KeyData &k) : datareel::DatabaseKeyB(raw) { set(k); }
  void set(const KeyData &k) {
    memset(raw, 0, sizeof(raw));
    memcpy(raw, k.prefix, 16);
    put_be(raw + 16, (uint64_t)k.event_us ^ 0x8000000000000000ULL);
    put_be(raw + 24, k.seq);
    raw[32] = k.subject;
    uint64_t f = (uint64_t)k.fau;
    memcpy(raw + 40, &f, 8);
  }
  KeyData get() const {
    KeyData k;
    memset(&k, 0, sizeof(k));
    memcpy(k.prefix, raw, 16);
    k.event_us = (int64_t)(get_be(raw + 16) ^ 0x8000000000000000ULL);
    k.seq = get_be(raw + 24);
    k.subject = raw[32];
    uint64_t f;
    memcpy(&f, raw + 40, 8);
    k.fau = (int64_t)f;
    return k;
  }
  size_t KeySize() override { return sizeof(raw); }
  int CompareKey(const datareel::DatabaseKeyB &key) const override {
    const uint8_t *o = (const uint8_t *)key.db_key;
    int c = memcmp(raw, o, KEY_BYTES);
    if(c) return c < 0 ? -1 : 1;
    uint64_t a, b;
    memcpy(&a, raw + 40, 8);
    memcpy(&b, o + 40, 8);
    return a < b ? -1 : a > b ? 1 : 0;
  }
  int operator==(const datareel::DatabaseKeyB &key) const { return CompareKey(key) == 0; }
  int operator>(const datareel::DatabaseKeyB &key) const { return CompareKey(key) > 0; }
  uint8_t raw[48];
};

inline void id_prefix(KeyData &k, uint64_t id) {
  memset(k.prefix, 0, sizeof(k.prefix));
  for(int b = 0; b < 8; b++) k.prefix[b] = (uint8_t)(id >> (56 - 8 * b));
}

inline bool product_prefix(KeyData &k, const std::string &p) {
  memset(k.prefix, 0, sizeof(k.prefix));
  if(p.empty() || p.size() > PRODUCT_KEY_MAX) return false;
  memcpy(k.prefix, p.data(), p.size());
  return true;
}

inline void class_prefix(KeyData &k, uint16_t cls) {
  memset(k.prefix, 0, sizeof(k.prefix));
  k.prefix[0] = (uint8_t)(cls >> 8);
  k.prefix[1] = (uint8_t)(cls & 0xFF);
}

inline bool key_product(const std::string &p) {
  if(p.size() <= PRODUCT_KEY_MAX) return true;
  static std::set<std::string> told;
  if(told.insert(p).second)
    std::cerr << "oca_db: product '" << p << "' is over " << PRODUCT_KEY_MAX << " characters: no finder key\n";
  return false;
}

// The day folder of a date under a database root: <root>/YYYY/MM/DD
inline std::string day_dir(const std::string &root, const std::string &day) {
  return root + "/" + day.substr(0, 4) + "/" + day.substr(5, 2) + "/" + day.substr(8, 2);
}

enum { IX_EVENT, IX_PRODUCT, IX_CLASS, IX_N };
static const char *INDEX_NAMES[IX_N] = {"by_event", "by_product", "by_class"};
const datareel::BtreeNodeOrder_t ORDER = 64;

// ----------------------------------------------------------- //
// The persistent object functions (gxPersistent, ocadb_object.h)
// ----------------------------------------------------------- //
inline __UWORD__ Object::ObjectLength() {
  return (__UWORD__)(sizeof(datareel::gxObjectHeader) + sizeof(ObjLinks) + body_cap);
}

inline datareel::gxDatabaseError Object::Write() {
  if(!pod || !pod->OpenDataFile()) return datareel::gxDBASE_NO_DATABASE_OPEN;
  datareel::gxDatabase *f = pod->OpenDataFile();
  std::string body = encode(*this);
  int64_t want = grows() ? (int64_t)body.size() * 5 / 4 + 512 : 0;
  body_cap = (uint32_t)std::max<int64_t>(std::max<int64_t>((int64_t)body.size(), capacity()), want);
  datareel::FAU_t at = f->Alloc(ObjectLength());
  if(!at) return f->GetDatabaseError() ? f->GetDatabaseError() : datareel::gxDBASE_MEM_ALLOC_ERROR;
  datareel::gxObjectHeader oh;
  oh.ClassID = (__LLWORD__)cls;
  oh.ObjectID = (__LLWORD__)seq;
  datareel::gxDatabaseError err = WriteObjectHeader(oh, at);
  if(err != datareel::gxDBASE_NO_ERROR) return err;
  ObjLinks l;
  memset(&l, 0, sizeof(l));
  l.magic = LINKS_MAGIC; l.version = version(); l.node = (uint8_t)node;
  l.crc32 = (uint32_t)datareel::calcCRC32(body.data(), (unsigned)body.size());
  l.body_len = (uint32_t)body.size(); l.body_cap = body_cap;
  l.parent = parent; l.next = next; l.first_child = first_child; l.last_child = last_child;
  std::string rest((const char *)&l, sizeof(l));
  rest += body;
  rest.resize(sizeof(l) + body_cap, '\0');
  err = f->Write(rest.data(), (__ULWORD__)rest.size(), at + OBJ_HEAD);
  if(err != datareel::gxDBASE_NO_ERROR) return err;
  objectaddress = at;
  addr = at;
  return datareel::gxDBASE_NO_ERROR;
}

inline datareel::gxDatabaseError Object::Read(datareel::FAU object_address) {
  if(!pod || !pod->OpenDataFile()) return datareel::gxDBASE_NO_DATABASE_OPEN;
  datareel::gxDatabase *f = pod->OpenDataFile();
  datareel::FAU_t at = (datareel::FAU_t)object_address;
  datareel::gxObjectHeader oh;
  datareel::gxDatabaseError err = ReadObjectHeader(oh, at);
  if(err != datareel::gxDBASE_NO_ERROR) return err;
  if((__LLWORD__)oh.ClassID != (__LLWORD__)cls) return datareel::gxDBASE_BAD_CLASS_ID;
  ObjLinks l;
  if((err = f->Read(&l, sizeof(l), at + OBJ_HEAD)) != datareel::gxDBASE_NO_ERROR) return err;
  if(l.magic != LINKS_MAGIC || l.body_len > l.body_cap) return datareel::gxDBASE_BAD_OBJECT_ADDRESS;
  datareel::FAU_t eof = f->GetEOF();
  if(at + OBJ_HEAD + (datareel::FAU_t)sizeof(l) + (datareel::FAU_t)l.body_len > eof)
    return datareel::gxDBASE_BAD_OBJECT_ADDRESS;
  std::string body(l.body_len, '\0');
  if(l.body_len && (err = f->Read(&body[0], l.body_len, at + OBJ_HEAD + (datareel::FAU_t)sizeof(l))) !=
                       datareel::gxDBASE_NO_ERROR)
    return err;
  if((uint32_t)datareel::calcCRC32(body.data(), (unsigned)body.size()) != l.crc32) return datareel::gxDBASE_CHECKSUM_ERROR;
  try { decode(*this, body); } catch(...) { return datareel::gxDBASE_BAD_OBJECT_ADDRESS; }
  seq = (uint64_t)(__LLWORD__)oh.ObjectID;
  addr = at; parent = l.parent; next = l.next; first_child = l.first_child; last_child = l.last_child;
  node = l.node; body_cap = l.body_cap;
  objectaddress = at;
  return datareel::gxDBASE_NO_ERROR;
}

inline bool Object::Rewrite(bool quiet) {
  if(!pod || !pod->OpenDataFile() || !addr) return false;
  datareel::gxDatabase *f = pod->OpenDataFile();
  ObjLinks l;
  if(f->Read(&l, sizeof(l), (datareel::FAU_t)addr + OBJ_HEAD) != datareel::gxDBASE_NO_ERROR || l.magic != LINKS_MAGIC)
    return false;
  std::string body = encode(*this);
  if(body.size() > l.body_cap) {
    if(!quiet)
      std::cerr << "oca_db: " << event_id << " outgrew its " << l.body_cap << " bytes (" << body.size()
                << "): not rewritten\n";
    return false;
  }
  l.crc32 = (uint32_t)datareel::calcCRC32(body.data(), (unsigned)body.size());
  l.body_len = (uint32_t)body.size();
  std::string rest((const char *)&l, sizeof(l));
  rest += body;
  rest.resize(sizeof(l) + l.body_cap, '\0');      // the links as read: a rewrite never moves the tree
  return f->Write(rest.data(), (__ULWORD__)rest.size(), (datareel::FAU_t)addr + OBJ_HEAD) == datareel::gxDBASE_NO_ERROR;
}

inline int Object::Delete() {
  std::cerr << "oca_db: " << event_id << ": objects are never deleted (a day is append only)\n";
  return 0;
}

// ----------------------------------------------------------- //
// One day's POD, its journal and its commit block
// ----------------------------------------------------------- //
class DayStore {
public:
  std::string dir, day, database;
  bool writer = false, dirty = false;
  uint8_t node = 1;
  DayCommit *commit = nullptr;
  std::string reconciled;       // set when the writer's open moved commit.bin to the DayHead (why)
  bool strict_commit = true;    // a failed journal commit throws (rolled back, never published)

  explicit DayStore(const ClassTable &t) : classes(t) {}
  ~DayStore() { close(); }

  // write: create the folder and files as needed (the journal first: it replays committed batches)
  bool open(const std::string &d, const std::string &date, bool write, bool journal = true) {
    dir = d; day = date; writer = write;
    std::error_code ec;
    if(write) std::filesystem::create_directories(dir, ec);
    else if(!std::filesystem::exists(dir + "/objects.gxd")) return false;
    std::string jnl = dir + "/day.jnl";
    unsigned long replayed = 0;
    if(write && journal && std::filesystem::exists(jnl) &&
       datareel::gxdJournal::Recover(jnl.c_str(), &replayed) == datareel::gxDBASE_NO_ERROR && replayed)
      std::cerr << "oca_db: " << date << ": the journal replayed " << replayed << " committed batch(es)\n";
    std::string gxd = dir + "/objects.gxd";
    bool fresh = !datareel::gxDatabase::Exists(gxd.c_str());
    if(!write && fresh) return false;
    std::string names[IX_N];
    const char *ifn[datareel::POD_MAX_INDEX];
    for(int i = 0; i < IX_N; i++) {
      names[i] = dir + "/" + INDEX_NAMES[i] + ".btx";
      ifn[i] = names[i].c_str();
      if(!fresh && !datareel::gxDatabase::Exists(ifn[i]))
        return fail(names[i] + " is missing: make the day again (--import from its export)");
    }
    datareel::gxDatabaseError err = pod_.Open(gxd.c_str(), ifn, IX_N, key_type_, ORDER,
                                              write ? datareel::gxDBASE_READWRITE : datareel::gxDBASE_READONLY,
                                              fresh ? STATIC_SIZE : (datareel::FAU_t)0);
    if(err != datareel::gxDBASE_NO_ERROR) return fail(gxd + ": " + datareel::gxDatabaseExceptionMessage(err));
    head_at_ = pod_.OpenDataFile()->StaticArea();
    if(fresh) {
      DayHead h;
      memset(&h, 0, sizeof(h));
      h.magic = HEAD_MAGIC; h.version = DB_VERSION;
      strncpy(h.day, date.c_str(), sizeof(h.day) - 1);
      strncpy(h.database, database.c_str(), sizeof(h.database) - 1);
      if(pod_.OpenDataFile()->Write(&h, sizeof(h), head_at_) != datareel::gxDBASE_NO_ERROR) return fail("no day head");
      pod_.Flush();
    } else {
      DayHead h;
      if(pod_.OpenDataFile()->Read(&h, sizeof(h), head_at_) == datareel::gxDBASE_NO_ERROR && h.magic == HEAD_MAGIC && h.version < DB_VERSION)
        return fail("the day is format version " + std::to_string(h.version) + " (an older index key): rebuild it from its export "
                    "(oca_db --import / oca_market_db, automate/oca_db_rebuild.sh)");
    }
    if(write && journal) {
      jrnl_.reset(new datareel::gxdJournal);
      if(jrnl_->Open(jnl.c_str()) != datareel::gxDBASE_NO_ERROR) { jrnl_.reset(); return fail("day.jnl will not open"); }
      jrnl_->Attach(pod_.OpenDataFile());
      for(int i = 0; i < IX_N; i++) jrnl_->Attach(pod_.Index(i));
    }
    commit = (DayCommit *)commit_map_.open(dir + "/commit.bin", 4096, write);
    if(!commit) return fail("commit.bin will not open");
    if(write) {
      if(commit->magic != COMMIT_MAGIC) {
        memset(commit, 0, sizeof(DayCommit));
        commit->magic = COMMIT_MAGIC; commit->version = DB_VERSION;
        strncpy(commit->day, date.c_str(), sizeof(commit->day) - 1);
      }
      if(!reconcile()) return fail("the day head is unreadable");
      seq_ = commit->last_seq; objects_ = commit->objects;
      commit->writer_pid = (int32_t)pid();
      commit->heartbeat_us = now_us();
    } else if(commit->magic != COMMIT_MAGIC) return fail("no commit block");
    return true;
  }

  void close() {
    if(writer && dirty && commit) {
      try { commit_batch(); }
      catch(const std::exception &e) {               // never out of a close (destructors call it)
        if(jrnl_) jrnl_->Rollback();
        dirty = false;
        std::cerr << "oca_db: " << e.what() << " (rolled back at close)\n";
      }
    }
    if(jrnl_) { jrnl_->Close(); jrnl_.reset(); }
    pod_.Close();
    commit_map_.close();
    commit = nullptr;
  }

  uint64_t objects() const { return objects_; }
  datareel::POD &pod() { return pod_; }
  const ClassTable &table() const { return classes; }

  // ---- writing (a batch: begun by the first write, ended by commit_batch) ----
  void begin() {
    if(dirty) return;
    commit->generation++;             // odd: inside a batch
    std::atomic_thread_fence(std::memory_order_seq_cst);
    dirty = true;
    unjournaled_ = !jrnl_ || jrnl_->Begin() != datareel::gxDBASE_NO_ERROR;
  }

  // Appends o as the last child of parent (0 = the day's root, set_root) through its own Write; indexes its event
  // id, its class and its products (the class's keys() when none are given). Returns its address, 0 on failure.
  int64_t append(Object &o, int64_t parent, const std::vector<std::string> &products = {}) {
    begin();
    o.Bind(&pod_);
    o.node = o.node ? o.node : node;
    o.seq = ++seq_;
    o.parent = parent; o.next = o.first_child = o.last_child = 0;
    if(o.narrative.empty()) o.narrative = o.narrate();
    if(!o.WriteObject(0)) { seq_--; return 0; }
    int64_t at = o.addr;
    if(parent) {                      // linked in as the parent's last child
      int64_t last = 0;
      read_i64(parent + OFF_LAST, last);
      if(last) write_i64(last + OFF_NEXT, at);
      else write_i64(parent + OFF_FIRST, at);
      write_i64(parent + OFF_LAST, at);
    }
    std::vector<std::string> own;
    if(products.empty()) o.keys(own);
    const std::vector<std::string> &prods = products.empty() ? own : products;
    KeyData k;
    memset(&k, 0, sizeof(k));
    k.seq = o.seq; k.fau = (int64_t)at; k.event_us = 0;
    id_prefix(k, fnv64(o.event_id)); insert(IX_EVENT, k);
    k.event_us = o.time_us;
    for(auto &p : prods) if(key_product(p) && product_prefix(k, p)) { k.subject = (uint8_t)o.cls; insert(IX_PRODUCT, k); }
    k.subject = 0;
    class_prefix(k, o.cls); insert(IX_CLASS, k);
    objects_++;
    return at;
  }

  // Rewrites an object's body in place (it must fit its capacity); the tree links are untouched
  bool rewrite(Object &o, bool quiet = false) {
    if(!o.addr) return false;
    o.Bind(&pod_);
    begin();
    std::string words = o.narrate();
    if(!words.empty()) o.narrative = words;
    return o.Rewrite(quiet);
  }

  void set_root(int64_t root) {
    begin();
    pending_root_ = root;
    have_root_ = true;
  }

  // The commit: the DayHead written in the batch, the batch journaled (one transaction), then the published point
  // moved (seqlock)
  void commit_batch() {
    if(!dirty) return;
    DayHead h;
    read_head(h);
    h.magic = HEAD_MAGIC; h.version = DB_VERSION;
    h.objects = objects_; h.last_seq = seq_;
    if(have_root_) h.root = pending_root_;
    pod_.OpenDataFile()->Write(&h, sizeof(h), head_at_);
    pod_.Flush();
    if(jrnl_ && !unjournaled_ && jrnl_->Commit(1) != datareel::gxDBASE_NO_ERROR && strict_commit)
      throw std::runtime_error(dir + ": the journal commit failed");
    if(!(commit->generation & 1)) commit->generation++;
    std::atomic_thread_fence(std::memory_order_seq_cst);
    commit->objects = objects_;
    commit->last_seq = seq_;
    commit->gxd_eof = (int64_t)pod_.OpenDataFile()->GetEOF();
    commit->root = h.root;
    have_root_ = false;
    commit->heartbeat_us = now_us();
    commit->writer_pid = (int32_t)pid();
    std::atomic_thread_fence(std::memory_order_seq_cst);
    commit->generation++;             // even: consistent
    commit_map_.flush(4096, true);
    dirty = false;
  }

  // Drops the open batch (the journal's Rollback: the files as at the last commit). false: no journal to roll back with
  bool rollback() {
    if(!dirty) return true;
    if(!jrnl_ || unjournaled_) return false;
    if(jrnl_->Rollback() != datareel::gxDBASE_NO_ERROR) return false;
    seq_ = commit->last_seq; objects_ = commit->objects; have_root_ = false;
    if(commit->generation & 1) commit->generation++;
    std::atomic_thread_fence(std::memory_order_seq_cst);
    dirty = false;
    return true;
  }

  // ---- reading ----
  int class_of(int64_t at) {
    datareel::gxObjectHeader oh;
    if(!at || pod_.OpenDataFile()->Read(&oh, sizeof(oh), (datareel::FAU_t)at) != datareel::gxDBASE_NO_ERROR) return 0;
    int c = (int)(__LLWORD__)oh.ClassID;
    return *classes.name_of(c) ? c : 0;
  }

  std::unique_ptr<Object> read(int64_t at) {
    std::unique_ptr<Object> o = classes.make(class_of(at));
    if(!o) return nullptr;
    o->Bind(&pod_);
    if(!o->ReadObject((datareel::FAU_t)at)) return nullptr;
    return o;
  }

  // The object with this event id, or 0 (an FNV collision reads on)
  int64_t find(const std::string &event_id) {
    uint64_t max_seq = writer ? UINT64_MAX : commit->last_seq;
    KeyData k;
    memset(&k, 0, sizeof(k));
    id_prefix(k, fnv64(event_id));
    std::string want((char *)k.prefix, 16);
    IxKey key(k), cmp;
    datareel::gxBtree *ix = pod_.Index(IX_EVENT);
    for(int f = ix->PartialFind(key, cmp); f; f = ix->FindNext(key, cmp)) {
      KeyData kd = key.get();
      if(memcmp(kd.prefix, want.data(), 16) != 0) break;
      if(kd.seq > max_seq) continue;
      std::unique_ptr<Object> o = read((int64_t)kd.fau);
      if(o && o->event_id == event_id) return o->addr;
    }
    return 0;
  }

  // The objects about a product (of one class when cls != 0), oldest first
  std::vector<int64_t> find_product(const std::string &product, int cls = 0) {
    std::vector<int64_t> out;
    KeyData k;
    memset(&k, 0, sizeof(k));
    if(!product_prefix(k, product)) return out;
    std::string want((char *)k.prefix, 16);
    IxKey key(k), cmp;
    datareel::gxBtree *ix = pod_.Index(IX_PRODUCT);
    for(int f = ix->PartialFind(key, cmp); f; f = ix->FindNext(key, cmp)) {
      KeyData kd = key.get();
      if(memcmp(kd.prefix, want.data(), 16) != 0) break;
      if(!committed_or_mine(kd)) continue;
      if(cls && kd.subject != cls) continue;
      out.push_back((int64_t)kd.fau);
    }
    return out;
  }

  // Every object of a class, oldest first
  std::vector<int64_t> find_class(int cls) {
    std::vector<int64_t> out;
    KeyData k;
    memset(&k, 0, sizeof(k));
    class_prefix(k, (uint16_t)cls);
    std::string want((char *)k.prefix, 16);
    IxKey key(k), cmp;
    datareel::gxBtree *ix = pod_.Index(IX_CLASS);
    for(int f = ix->PartialFind(key, cmp); f; f = ix->FindNext(key, cmp)) {
      KeyData kd = key.get();
      if(memcmp(kd.prefix, want.data(), 16) != 0) break;
      if(!committed_or_mine(kd)) continue;
      out.push_back((int64_t)kd.fau);
    }
    return out;
  }

  int64_t root() const { return writer && have_root_ ? pending_root_ : (commit ? commit->root : 0); }

  // Preorder walk of the tree from addr (the root when 0): fn(object, depth)
  void walk(const std::function<void(Object &, int)> &fn, int64_t at = 0) {
    if(!at) at = root();
    walk_from(at, 0, fn);
  }

  // A reader's consistent view: run fn while the generation is even and unchanged (tries up to 500 times)
  bool consistent(const std::function<void()> &fn) {
    for(int i = 0; i < 500; i++) {
      if(!commit) return false;
      uint64_t g = commit->generation;
      if(g & 1) { sleep_ms(2); continue; }
      std::atomic_thread_fence(std::memory_order_seq_cst);
      pod_.OpenDataFile()->TestFileHeader();
      for(int x = 0; x < IX_N; x++) pod_.Index(x)->ReadBtreeHeader();
      fn();
      std::atomic_thread_fence(std::memory_order_seq_cst);
      if(commit->generation == g) return true;
    }
    return false;
  }

  // --check: '' when the day is sound. Every object of the tree read through its class, sequences unique and at most
  // last_seq, the tree's count = the committed objects, every event key finds its object, commit.bin = the DayHead
  std::string check() {
    std::string why;
    bool ok = consistent([&]() {
      why.clear();
      DayHead h;
      if(!read_head(h)) { why = "no day head"; return; }
      if(h.objects != commit->objects || h.last_seq != commit->last_seq || h.root != commit->root)
        why = "commit.bin (" + std::to_string(commit->objects) + " objects, seq " + std::to_string(commit->last_seq) +
              ") is not the day head (" + std::to_string(h.objects) + ", " + std::to_string(h.last_seq) + ")";
      std::set<uint64_t> seqs;
      uint64_t n = 0;
      walk([&](Object &o, int) {
        n++;
        if(!seqs.insert(o.seq).second && why.empty()) why = "sequence " + std::to_string(o.seq) + " used twice";
        if(o.seq > commit->last_seq && why.empty()) why = "sequence " + std::to_string(o.seq) + " past the commit";
        if(why.empty() && find(o.event_id) != o.addr) why = o.event_id + ": its event key finds another object";
      });
      if(why.empty() && n != commit->objects)
        why = "the tree holds " + std::to_string(n) + " objects, the commit says " + std::to_string(commit->objects);
    });
    if(!ok) return "the writer kept the day busy";
    return why;
  }

private:
  const ClassTable &classes;

  bool fail(const std::string &why) {
    std::cerr << "oca_db: " << dir << ": " << why << "\n";
    close();
    return false;
  }
  bool read_head(DayHead &h) {
    return pod_.OpenDataFile()->Read(&h, sizeof(h), head_at_) == datareel::gxDBASE_NO_ERROR && h.magic == HEAD_MAGIC;
  }
  // The writer's open: commit.bin follows the DayHead (what the files and the journal hold)
  bool reconcile() {
    DayHead h;
    if(!read_head(h)) return false;
    bool odd = commit->generation & 1;
    if(odd || h.objects != commit->objects || h.last_seq != commit->last_seq || h.root != commit->root) {
      reconciled = "commit block moved to the day head: " + std::to_string(h.objects) + " objects, seq " +
                   std::to_string(h.last_seq) + " (it said " + std::to_string(commit->objects) + ", seq " +
                   std::to_string(commit->last_seq) + (odd ? ", left inside a batch" : "") + ")";
      std::cerr << "oca_db: " << day << ": " << reconciled << "\n";
      if(!odd) commit->generation++;
      std::atomic_thread_fence(std::memory_order_seq_cst);
      commit->objects = h.objects; commit->last_seq = h.last_seq; commit->root = h.root;
      commit->gxd_eof = (int64_t)pod_.OpenDataFile()->GetEOF();
      std::atomic_thread_fence(std::memory_order_seq_cst);
      commit->generation++;
      commit_map_.flush(4096, true);
    }
    return true;
  }
  bool committed_or_mine(const KeyData &k) const { return writer || k.seq <= commit->last_seq; }
  void insert(int i, const KeyData &k) { IxKey key(k), cmp; pod_.Index(i)->Insert(key, cmp); }
  bool read_i64(int64_t at, int64_t &v) {
    return pod_.OpenDataFile()->Read(&v, 8, (datareel::FAU_t)at) == datareel::gxDBASE_NO_ERROR;
  }
  bool write_i64(int64_t at, int64_t v) {
    return pod_.OpenDataFile()->Write(&v, 8, (datareel::FAU_t)at) == datareel::gxDBASE_NO_ERROR;
  }
  void walk_from(int64_t at, int depth, const std::function<void(Object &, int)> &fn) {
    while(at) {
      std::unique_ptr<Object> o = read(at);
      if(!o) return;
      if(!writer && o->seq > commit->last_seq) return;   // a reader stops at what is not committed yet
      fn(*o, depth);
      if(o->first_child) walk_from(o->first_child, depth + 1, fn);
      at = depth == 0 ? 0 : o->next;   // the root has no siblings
    }
  }

  std::unique_ptr<datareel::gxdJournal> jrnl_;
  datareel::POD pod_;
  IxKey key_type_;
  datareel::FAU_t head_at_ = 0;
  MappedFile commit_map_;
  uint64_t seq_ = 0, objects_ = 0;
  bool unjournaled_ = false;
  int64_t pending_root_ = 0;
  bool have_root_ = false;
};

// Find() through a store: by event id in index 0 (1 = stored)
inline int Object::Find() { return 0; }   // objects are found through DayStore::find (it knows the class table)

}  // namespace ocadb

#endif  // __OCADB_STORE_H__
