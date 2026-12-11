# oca_picks_app

The OCA picks: the CIP day trade list with each pick's plan, what the trader did with it and its headlines. Native wxWidgets (static wx 3.3.4), read only, on the files OCA already writes (ocamon/records_model.h);
the window is ocamon/records_window.h, shared with the other two record windows.

| | |
|---|---|
| Status | being built (11/25/2026) |
| Language | C++17, wxWidgets 3.3 (static, the EPDB build) |
| Builds | `oca_picks_app` -> cpp/bin/oca_picks_app (with the other C++ windows; skipped without a static wxWidgets) |
| Runs from | the launcher (automate/oca_launcher.sh), the GNOME menu, by hand |
| Reads | see ocamon/records_model.h (picks) |
| Writes | nothing |
| Development version | oca_public python/oca_monitor/picks_app.py (its --dump is equal: automate/tests/monitor_parity.py) |

## Files

| File | What it is for |
|---|---|
| oca_picks_app.cpp | the program: the window, or --dump |

## Build and test

    automate/oca_build.sh oca_picks_app
    cpp/bin/oca_picks_app --dump
