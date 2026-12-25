# tests

oca_monitor tests, with no display: a small data root (an account with a position and an order, today's ledger,
the trader page, a products snapshot, a CIP list, a regression fit, a dev core) in a temp folder.

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| test_monitor.py | the formats and JSON text, the CSV reader, each window's --dump on the fixture, the journal / picks / news learning records, the flow replay, the manual ticket summary, the trader actions (virtual only, files and record), the data roots, the launcher example (--check, --list) and the wrappers |
| test_roots_fresh.py | the windows' core pickers follow new cores and core.json labels (12/23, oca_prod roots_fresh_test.cpp's twin) |
