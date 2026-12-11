// ----------------------------------------------------------- //
// C++ Source Code File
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
// oca_db_test: the OCA object layer's tests, on the market database's classes, in a scratch folder (never
// $OCA_DATA): a day written in batches, read back by a reader, the tree, the three indexes, an in-place rewrite,
// the checks, the text export and its import (byte-equal round trip), a cut or changed export refused, the JSONL
// import (Python's NaN, parents by event id, a wrong member name refused, a second run skipping what is there).
// One line per check; exit 0 when all pass.
// ----------------------------------------------------------- //

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "market_objects.h"
#include "ocadb_export.h"
#include "ocadb_store.h"

namespace fs = std::filesystem;
using namespace ocamarket;

static int failures = 0;
static void check(bool ok, const std::string &what) {
  std::cout << (ok ? "ok   " : "FAIL ") << what << "\n";
  if(!ok) failures++;
}

static void fill_day(ocadb::DayStore &st, const std::string &day) {
  MarketDay md;
  md.event_id = day_id(day); md.time_us = 1795035600LL * 1000000; md.day = day; md.weekend = 0; md.source = "test";
  int64_t root = st.append(md, 0);
  st.set_root(root);
  for(const char *p : {"BTC-USD", "ETH-USD", "SOL-USD"}) {
    CoinDay c;
    c.event_id = coin_id(day, p); c.time_us = md.time_us; c.product_id = p; c.price = 100.5; c.change_24h_pct = -2.25;
    c.quote_volume_24h = 1.5e9; c.source = "coinbase";
    int64_t at = st.append(c, root);
    CandleSet cs;
    cs.event_id = candles_id(day, p, "ONE_HOUR"); cs.product_id = p; cs.granularity = "ONE_HOUR"; cs.source = "coinbase";
    for(int h = 0; h < 24; h++) {
      cs.start.push_back(1795035600.0 + h * 3600); cs.open.push_back(100 + h); cs.high.push_back(101.25 + h);
      cs.low.push_back(99.125 + h); cs.close.push_back(100.5 + h); cs.volume.push_back(h == 5 ? ocadb::nan() : 10.0 / 3);
    }
    st.append(cs, at);
    BookSnapshot b;
    b.event_id = book_id(day, p, "120000"); b.time_us = 1795078800LL * 1000000; b.product_id = p;
    b.best_bid = 100.0; b.best_ask = 100.1; b.mid = 100.05; b.spread_pct = 0.1 / 100.05 * 100; b.source = "coinbase";
    st.append(b, at);
  }
  st.commit_batch();
}

int main() {
  const char *tmp = getenv("TMPDIR");
  std::string tmpl = std::string(tmp && *tmp ? tmp : "/tmp") + "/oca_db_test.XXXXXX";
  std::vector<char> t(tmpl.begin(), tmpl.end());
  t.push_back('\0');
  if(!mkdtemp(t.data())) { perror("mkdtemp"); return 1; }
  fs::path dir = t.data();
  const std::string day = "2026-11-18";
  const ocadb::ClassTable &tab = classes();

  std::string a_dir = (dir / "a").string(), text;
  {
    ocadb::DayStore st(tab);
    st.database = "market";
    check(st.open(a_dir, day, true), "writer opens a new day");
    fill_day(st, day);
    check(st.objects() == 10, "10 objects written (a day, 3 coins, 3 candle sets, 3 books)");
    // an in-place rewrite of a CoinDay (capacity 1024)
    int64_t at = st.find(coin_id(day, "ETH-USD"));
    auto o = st.read(at);
    auto *c = (CoinDay *)o.get();
    c->price = 3333.25;
    c->narrative.clear();
    check(st.rewrite(*c) && (st.commit_batch(), true), "CoinDay rewritten in place");
    st.close();
  }
  {
    ocadb::DayStore rd(tab);
    rd.database = "market";
    check(rd.open(a_dir, day, false), "reader opens the day");
    int n = 0;
    rd.consistent([&]() { n = 0; rd.walk([&](ocadb::Object &, int) { n++; }); });
    check(n == 10, "the tree walk sees 10 objects");
    auto eth = rd.read(rd.find(coin_id(day, "ETH-USD")));
    check(eth && ((CoinDay *)eth.get())->price == 3333.25 && eth->narrative.find("3333.25") != std::string::npos,
          "the rewrite is read back, with its narrative made again");
    check(rd.find_product("SOL-USD").size() == 3, "by_product: SOL-USD has its CoinDay, CandleSet and BookSnapshot");
    check(rd.find_product("SOL-USD", CLS_CANDLE_SET).size() == 1, "by_product filtered to one class");
    check(rd.find_class(CLS_BOOK).size() == 3, "by_class: 3 BookSnapshots");
    auto cs = rd.read(rd.find(candles_id(day, "BTC-USD", "ONE_HOUR")));
    auto *cset = (CandleSet *)cs.get();
    check(cset && cset->start.size() == 24 && std::isnan(cset->volume[5]) && cset->volume[4] == 10.0 / 3,
          "CandleSet arrays read back exactly (NaN kept, not 0)");
    check(rd.check().empty(), "--check: the day is sound");
    text = ocadb::export_text(rd);
    check(text.rfind("# oca-db-export 1 database=market day=2026-11-18 objects=10\n", 0) == 0 &&
              text.find("# checksum crc32=") != std::string::npos,
          "text export: header and checksum");
    check(ocadb::round_trip(rd, (dir / "rt").string()).empty(), "export -> import -> export is byte-equal");
    std::string why, p1 = ocadb::export_day(rd, (dir / "export").string(), &why);
    std::string p2 = ocadb::export_day(rd, (dir / "export").string(), &why);
    check(!p1.empty() && p1 == p2 && fs::path(p1).filename() == "18.txt", "export written once (the same text kept)");
    rd.close();
  }
  {
    // a cut export and a changed export are refused
    ocadb::DayStore st(tab);
    st.database = "market";
    st.open((dir / "cut").string(), day, true);
    std::string cut = text.substr(0, text.find("# checksum"));
    check(!ocadb::import_text(st, cut).empty(), "an export without its checksum line is refused");
    st.rollback();
    st.close();
    ocadb::DayStore st2(tab);
    st2.database = "market";
    st2.open((dir / "changed").string(), day, true);
    std::string changed = text;
    size_t at = changed.find("price=");
    changed[at + 6] = changed[at + 6] == '9' ? '8' : '9';
    check(!ocadb::import_text(st2, changed).empty(), "a changed export (checksum mismatch) is refused");
    st2.rollback();
  }
  {
    // JSONL import, as oca_public writes it (json.dumps(allow_nan=True))
    std::string jl =
        "{\"class\": \"MarketDay\", \"event_id\": \"market:2026-11-19\", \"time_us\": 1, \"day\": \"2026-11-19\", "
        "\"weekend\": false, \"products\": 1, \"source\": \"oca_public\"}\n"
        "{\"class\": \"CoinDay\", \"event_id\": \"market:2026-11-19:coin:BTC-USD\", \"parent\": \"market:2026-11-19\", "
        "\"product_id\": \"BTC-USD\", \"price\": 91234.5, \"change_24h_pct\": NaN, \"new\": true, \"source\": \"coinbase\"}\n"
        "{\"class\": \"CandleSet\", \"event_id\": \"market:2026-11-19:candles:BTC-USD:ONE_MINUTE\", "
        "\"parent\": \"market:2026-11-19:coin:BTC-USD\", \"product_id\": \"BTC-USD\", \"granularity\": \"ONE_MINUTE\", "
        "\"start\": [1795100400, 1795100460], \"open\": [1, 2], \"high\": [1.5, 2.5], \"low\": [0.5, NaN], "
        "\"close\": [1.25, 2.25], \"volume\": [3, 4]}\n"
        "{\"class\": \"CoinDay\", \"event_id\": \"market:2026-11-19:coin:ETH-USD\", \"parent\": \"market:2026-11-19\", "
        "\"product_id\": \"ETH-USD\", \"prise\": 3000}\n";
    ocadb::DayStore st(tab);
    st.database = "market";
    st.open((dir / "jsonl").string(), "2026-11-19", true);
    std::istringstream in(jl);
    ocadb::JsonlResult r = ocadb::import_jsonl(st, in, "test.jsonl");
    check(r.lines == 4 && r.objects == 3 && r.errors.size() == 1 && r.errors[0].find("prise") != std::string::npos,
          "JSONL: 3 objects in, a wrong member name refused by name");
    auto btc = st.read(st.find("market:2026-11-19:coin:BTC-USD"));
    auto *b = (CoinDay *)btc.get();
    check(b && b->price == 91234.5 && std::isnan(b->change_24h_pct) && b->is_new == 1 && std::isnan(b->volume_24h) &&
              b->parent == st.root(),
          "JSONL: values, NaN and a missing number as NaN, true as 1, the parent by event id");
    auto cs = st.read(st.find("market:2026-11-19:candles:BTC-USD:ONE_MINUTE"));
    check(cs && cs->parent == btc->addr && std::isnan(((CandleSet *)cs.get())->low[1]), "JSONL: arrays with NaN");
    std::istringstream again(jl);
    ocadb::JsonlResult r2 = ocadb::import_jsonl(st, again, "test.jsonl");
    check(r2.objects == 0 && r2.skipped == 3, "JSONL run again: what is there is skipped");
    check(st.check().empty(), "the JSONL day is sound");
    st.close();
  }
  std::error_code ec;
  fs::remove_all(dir, ec);
  std::cout << (failures ? "FAILED: " + std::to_string(failures) + " check(s)" : std::string("all checks passed")) << "\n";
  return failures ? 1 : 0;
}
