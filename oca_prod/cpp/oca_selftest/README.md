# oca_selftest

Checks that the vendored DataReel 7.5.2 and oca_common work on this node, before any oca_prod program runs on it (the
first thing to run on a new node, such as the backup node backup-host): a database record written and read back, 1,000 B-tree
keys inserted, found and walked in order, 500 vectors in a vector index where `Exact()` finds each stored vector
first and `Search()` agrees with it, every golden clock case, and the oca.env reader.

| | |
|---|---|
| Status | production (a check) |
| Language | C++ |
| Builds | `oca_selftest` -> cpp/bin/oca_selftest |
| Runs from | by hand, after every build on a node |
| Reads | cpp/oca_common/clock_cases.txt (or `--cases FILE`) |
| Writes | a scratch folder under `$TMPDIR` or `/tmp` (removed), or the folder given as its argument |

## Files

| File | What it is for |
|---|---|
| oca_selftest.cpp | the checks; one line per check, exit 0 when all pass |

## Build and test

    cmake --build cpp/build --target oca_selftest && cpp/bin/oca_selftest
