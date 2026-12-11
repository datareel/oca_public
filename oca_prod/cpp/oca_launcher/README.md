# oca_launcher

oca_prod's app launcher: one window of square tiles, one per app, that starts the C++ OCA windows (the monitor and
trade windows in cpp/bin). C++ with a plain text config (osa_prod osa_launcher carried over, 11/25/2026); oca_public keeps its own Python launcher
for its Python Tk windows.

| | |
|---|---|
| Status | production |
| Language | C++17, wxWidgets 3.3 (static, the EPDB build) |
| Builds | `oca_launcher` -> cpp/bin (with the other C++ windows; skipped without a static wxWidgets) |
| Runs from | automate/oca_launcher.sh, by hand |
| Reads | ~/.config/oca/oca_prod_launcher.cfg (or $OCA_LAUNCHER_CONFIG / --config), automate/oca_launcher.example.cfg, /proc (which apps run) |
| Writes | the config on the first run (from the example) and when an app is added (old file kept as .bak), <config>.offered, <config>.window (size and place), ~/.cache/oca_prod_launcher/<app>.log |

## Use

    automate/oca_launcher.sh                 the window
    automate/oca_launcher.sh --list          the apps and their state, no display
    automate/oca_launcher.sh --check         exit 0 when every app can start

Click a tile to start its app (detached: closing the launcher leaves it running); right-click for its log and
command; hover for its description. The dot is green while the app runs, grey when it can start, red when it
cannot (hover says why). Add, Edit config, Reload and Logs are under the tiles.

## The config

One `[section]` per app; `command` (with `{repo}` = this oca_prod checkout, `{home}`, `{data}`), and optional
`description`, `group`, `label`, `added`. Lines starting with # or ; are comments. An app added to the example
later with `added = YYYY-MM-DD` is appended to an existing config once. The full description is in
launcher_config.h.

## Files

| File | What it is for |
|---|---|
| launcher_config.h | the config (read, add, merge the example's new apps), the command line, the running check, the start (no GUI) |
| oca_launcher.cpp | the window, --list and --check |

Test: automate/tests/gui_start_test.sh (--version, --check and --list on the example).
