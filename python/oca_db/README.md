# oca_db

The Python side of the OCA object databases. oca_prod owns the databases (DataReel 7.4 object databases, its
`cpp/oca_db/FORMAT.md`); oca_public writes each OCA day's objects as JSONL in exactly their class shape and oca_prod
imports them day by day. Every object carries a plain-words narrative (the OODB rule). Replication is off.

| | |
|---|---|
| Status | being built (phase 6) |
| Language | Python 3.9+ |
| Runs from | `python3 -m oca_db days|read DATABASE [DAY]` (reader.py), `python3 -m oca_db import EXPORT` and `import-feed DATABASE [--day D]` (writer.py), `python3 -m oca_db feed cip|learn|outcome|news|realtime|journal|settings ...`, `python3 -m oca_db check FILE` (no cron yet) |
| Reads | PROD's `$OCA_DATA/db/<database>/oodb/` (reader.py, read only: flags/dev_databases), `$OCA_DATA/screeners/cip/reports/`, `$OCA_DATA/screeners/cip/validation/`, `$OCA_DATA/trading/coinbase/<mode>/<day>.jsonl` |
| Writes | `$OCA_DATA/var/oca_db/<database>/<YYYY-MM-DD>.jsonl` (temporary feed; the durable copy is oca_prod's database and export); with writer.py a DEV database's own days, `$OCA_DATA/db/<database>/oodb/` (only a database flags/dev_databases lets DEV write: standalone, or no flag file) |
| Databases | market (1-19), CIP run (20-39), learning (40-59), news (60-79), news learning (80-89), patterns (90-99), forecast (100-109), realtime events (120-139), journal (140-159), settings history (160-169); regression classes come with the regression port. oca_prod is the primary writer (owner 11/18); these feeds are DEV's |
| Production version | oca_prod cpp/oca_db, cpp/oca_market_db and the importers |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package and its map |
| __main__.py | `python3 -m oca_db` |
| cli.py | feed, check, days, read, import and import-feed commands |
| writer.py | writes the day stores in Python with the DataReel 7.5.2 `datareel` module (Database, BTree, Journal): the same files as oca_prod's C++ writer (either side reads the other's days); a day from its export (import) or from a JSONL feed (import-feed), writer.lock, the crash repair of the day head |
| reader.py | reads oca_prod's databases from Python with the DataReel 7.5.2 `datareel` module (read only): days, a day's objects in tree order, by class / coin, parents; today's day read like oca_prod's readers (whole commits only); export_text() = oca_prod's export byte for byte |
| jsonl.py | make (one object, typed and checked), append (skips event ids already in the day), read, check (parents before children) |
| spec.py | every class: id, database, parent, members and types; CSV columns -> members; row checks |

## Directories

| Directory | What it is for |
|---|---|
| feeds/ | the builders: CIP run and learning |
| tests/ | spec, writer and feed tests (made-up runs and a virtual trader day) |

## The datareel module (DataReel 7.5.2)

DEV's database code is all Python: it writes the day feeds (JSONL) and reads PROD's databases with DataReel's own
Python module, no C++ helper. Install the wheel once per host (CPython 3.12, RHEL 9 / 10):

    python3 -m pip install --user --no-index datareel-7.5.2-cp312-cp312-linux_x86_64.whl
    python3 -c "import datareel; print(datareel.__version__)"      # 7.5.2

The wheel is on the DataReel release page (https://datareel.com, release 7.5.2), or built from the DataReel source
(tag 7.5.2, python/). Any 7.5 release works (7.5b3.post1 or later has the static area writer.py needs); 7.5.2 is the
one oca_prod vendors and tests. writer.py makes DEV's own days in oca_prod's format version 2
(the byte-sortable 48-byte index key). DEV still never writes PROD's databases: the import commands refuse a
database flags/dev_databases keeps read only. oca_prod's automate/tests/db_writer_parity.py proves the two writers
make the same days (exports byte-equal, each side reads the other's).

