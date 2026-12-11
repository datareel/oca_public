# oca_patterns

The crypto pattern study (owner 11/05: trade repeating setups, never forecasts): four setups detected on the most
traded Coinbase coins' hourly bars (the day VWAP resets at 00:00 ET), each detection's outcome 4 and 12 hours on, a
summary per setup and BTC regime, and the Patterns DB feed (PROD the primary writer). The twin of oca_public's
python/oca_patterns and oca_db/feeds/patterns.py (automate/tests/patterns_parity.py). It measures; it does not predict.

| | |
|---|---|
| Status | built and parity-tested; oca_cip_manager runs it Sundays at 02:20 ET (the patterns job) |
| Language | C++17 |
| Builds | `oca_patterns` -> cpp/bin/oca_patterns |
| Runs from | automate/oca_run.sh patterns, or by hand: oca_patterns study [--coins 40] [--days 30] |
| Reads | the Coinbase products snapshot, hourly bars through the bar cache |
| Writes | `$OCA_DATA/var/oca_patterns/study.json`, `detections.jsonl`; the feed `var/oca_db/patterns/<day>.jsonl` |
| Development version | oca_public python/oca_patterns |

## Files

| File | What it is for |
|---|---|
| patterns.h | the setups (day VWAP, ATR, the four detectors), outcomes, the study's collect / summarize / narrative, the Patterns DB objects |
| oca_patterns.cpp | the program: study (and the feed) |

## Build and test

    cmake --build cpp/build --target oca_patterns
    automate/tests/patterns_parity.py --public <oca_public>/python --dir <scratch> [--seed 3 --days 30 --coins 8]
