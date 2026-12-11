# oca_learn

The OCA news learning: every coin that moved 15% or more in a day, whether the news saw it coming, the catalysts, words and sources. Native wxWidgets (static wx 3.3.4), read only, on the files OCA already writes (ocamon/records_model.h);
the window is ocamon/records_window.h, shared with the other two record windows.

| | |
|---|---|
| Status | being built (11/25/2026) |
| Language | C++17, wxWidgets 3.3 (static, the EPDB build) |
| Builds | `oca_learn` -> cpp/bin/oca_learn (with the other C++ windows; skipped without a static wxWidgets) |
| Runs from | the launcher (automate/oca_launcher.sh), the GNOME menu, by hand |
| Reads | see ocamon/records_model.h (learn) |
| Writes | nothing |
| Development version | oca_public python/oca_monitor/learn_app.py (its --dump is equal: automate/tests/monitor_parity.py) |

## Files

| File | What it is for |
|---|---|
| oca_learn.cpp | the program: the window, or --dump |

## Build and test

    automate/oca_build.sh oca_learn
    cpp/bin/oca_learn --dump
