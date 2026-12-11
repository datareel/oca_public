# oca_monitor

The OCA Tk windows and their launcher: oca_prod's C++ windows (cpp/oca_cockpit, oca_trader_flow, oca_trades,
oca_models, oca_manual_trade, oca_journal_app, oca_picks_app, oca_learn and cpp/ocamon) carried over to Python Tk, the same way osa_public keeps a Tk twin of
every osa_prod window. Each read-only window's `--dump` text equals its C++ twin's (oca_prod
automate/tests/monitor_parity.py checks it on a fixture root and on the live root). The person starts them from the
launcher, the GNOME menu or the automate/oca_*_gui.sh wrappers.

| | |
|---|---|
| Status | being built (11/25/2026) |
| Language | Python 3.9+ (tkinter; no other package) |
| Runs from | automate/oca_launcher.sh and automate/oca_<window>_gui.sh, by hand |
| Reads | `$OCA_DATA` and each dev core (cores/<name>/): var/oca_db/learn and journal/, var/oca_news/ and learn/, trading/coinbase/<mode>/ (account.json, <day>.jsonl, human/, manual/status.json), trading/KILL, screeners/cip/trader/, screeners/*/reports/, var/oca_market/ (products, candles), var/oca_regression/, var/oca_news/, var/*_manager/, proc/oca_process_check.json |
| Writes | only from a person's action, virtual traders only: <mode>/human/controls.json and human/commands/, <mode>/manual/tickets/, db/regression/cip/human.json (dev cores), db/monitor/human_actions.jsonl; the launcher's ~/.config/oca/oca_launcher.ini |
| Production version | oca_prod cpp/oca_cockpit, oca_trader_flow, oca_trades, oca_models, oca_manual_trade, oca_launcher, ocamon |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| common.py | number formats, nlohmann-like JSON text, the CSV reader, data roots, colours and Tk helpers (cpp/ocamon/view_common) |
| cockpit_model.py | what the cockpit shows, read from the data roots (cpp/ocamon/cockpit_model.h) |
| cockpit_app.py | the cockpit: every account and trader; `--dump`; the shared command line parser |
| flow_model.py | one trader day as lanes, one per coin (cpp/ocamon/flow_model.h) |
| trader_flow_app.py | the trader flow: lanes, replay slider, event log; `--dump` |
| trades_app.py | one trader's positions and results, the net-by-day chart, what works; `--dump` |
| models_app.py | every model output as a sortable table with the coin's hourly chart; the CIP regression controls (dev cores); `--dump` |
| manual_trade_app.py | the manual ticket window (virtual accounts only), checked by oca_trader/manual.py; `--check FORM.json` |
| records.py | the journal, picks and news learning records from OCA's own files: learn / journal feeds, the CIP list, the ledger, the news (cpp/ocamon/records_model.h) |
| records_app.py | the window of the three: header, sortable tabs, root / mode / day / days, --dump (cpp/ocamon/records_window.h) |
| journal_app.py | the trading journal: trades, fills, lessons, refusals, missed wins, loss reviews by day |
| picks_app.py | the CIP picks: each pick's plan, the trader's verdict and its headlines |
| learn_app.py | the news learning: the 15% movers, caught or why missed, catalysts, words, sources |
| actions.py | the right-click trader actions (block, size factor, cancel, sell now, raise the stop, pause): virtual traders only |
| launcher.py | the OCA apps launcher (osa_public's carried over); `--list` / `--check` need no display |

## Directories

| Directory | What it is for |
|---|---|
| icons/ | the OCA coin PNGs (it has its own README.md) |
| tests/ | the tests with no display (it has its own README.md) |

## Build and test

    automate/tests/run_tests.sh oca_monitor
    automate/oca_cockpit_gui.sh --dump        (and the other windows' --dump)

## Notes

DEV is virtual only: the trader actions, manual tickets and regression controls refuse a live, paper or preview
target, and the manual window lists only the virtual accounts. The windows set their WM_CLASS (oca_<window>_tk) so
GNOME shows the coin in the task bar once automate/oca_desktop_files.sh --install has run.
