# oca_db

The object database layer every OCA database is built on: typed persistent objects (DataReel gxPersistent) in one
POD per OCA day, a tree of parent and child links, three B-tree indexes (event id, product, class), the
write-ahead journal and a seqlock commit block for readers, the plain-words narrative of each object, the nightly
text export (the master copy) with its import and round trip, and the JSONL import of oca_public's files. Ported
from osa_prod's news object layer (cpp/osa_news_db), without its replication parts.

| | |
|---|---|
| Status | production (step 2) |
| Language | C++17, header only (oca_db_test is the program) |
| Builds | cmake INTERFACE target `oca_db`; `oca_db_test`, `oca_db` (target oca_db_tool), `oca_feed` -> cpp/bin/ |
| Databases | FORMAT.md (files, encodings, export, JSONL, class id ranges) |

## Files

| File | What it is for |
|---|---|
| feeds.h | the cip and learn feeds from production's files (oca_public's feeds/cip.py and feeds/learn.py twins) |
| feeds_more.h | the journal (refusals, missed winners, scorecard), settings history (snapshots, changed keys), realtime events (market, trader, manager runs) and the futures shorts learn feeds |
| FORMAT.md | the on-disk layout, the export and JSONL formats, the class id ranges, the market classes |
| gen_spec.py | writes spec_classes.h from oca_public's python/oca_db/spec.py (the shared class list) |
| oca_db.cpp | the program for the spec databases: import a feed or JSONL, export, import an export, check, show, classes |
| oca_db_test.cpp | the layer's tests on the market classes (21 checks; a scratch folder, never $OCA_DATA) |
| oca_feed.cpp | the feed program: oca_feed cip --stamp S, oca_feed learn --day D |
| ocadb_export.h | text export / import / round trip, Python JSON (NaN), the JSONL import, UTC ISO times |
| ocadb_generic.h | GenericObject: a persistent class defined by a spec schema (members in order, the same body and export) |
| ocadb_object.h | Object (gxPersistent), the member Visitor, ClassTable, the binary and text codecs |
| ocadb_platform.h | the commit block mapping, pid, sleep, time, FNV-64, node id |
| spec_classes.h | GENERATED (gen_spec.py): the CIP run, learning, news, news learning and pattern classes |
| ocadb_store.h | DayStore: one day's POD, journal, commit block, append / rewrite / find / walk / check |

## Build and test

    cmake --build cpp/build --target oca_db_test && cpp/bin/oca_db_test
