# oca_regression

How far the CIP picks and the trader miss, and the bounded corrections that close the gap: OSA's regression carried
over to 24/7 crypto, with the day's time blocks (Asia, Europe, US, US evening, Asia evening) in place of the stock
sessions. Corrections are measured errors of a repeating setup, shrunk by n / (n + 20) and capped; they are never a
price forecast. Nothing applies them to a live list: dev cores and the backtest use them until personal turns them on.
The twin of oca_public's python/oca_regression (automate/tests/regression_parity.py).

| | |
|---|---|
| Status | step 11: the CIP and trader fits, show and backtest built and parity-tested |
| Language | C++17 |
| Builds | `oca_regression` -> cpp/bin/oca_regression |
| Runs from | automate/oca_run.sh regression_fit (oca_cip_manager, 01:00 ET), or by hand: fit cip, show cip, backtest |
| Reads | `$OCA_DATA/screeners/cip/validation/learning.jsonl`, `learning_blocks.jsonl` (oca_cip_validate); `trading/coinbase/<mode>/<day>.jsonl` (trader fit) |
| Writes | `$OCA_DATA/var/oca_regression/<cip or trader>/corrections.json` (+ history/, the last 200) |
| Development version | oca_public python/oca_regression |

## Files

| File | What it is for |
|---|---|
| regression.h | statistics (shrink, clamp, ridge), the CIP fit (list bias, feature ridge, level factors, block offsets, findings), the score adjustment, the walk-forward backtest, the corrections files |
| trader_model.h | the trader fit: the round trips of a mode's ledgers (report.collect) by exit mode, entry mode and weekday / weekend |
| oca_regression.cpp | the program: fit, show, backtest |

## Build and test

    cmake --build cpp/build --target oca_regression
    automate/tests/regression_parity.py --public <oca_public>/python --dir <scratch> [--days 40 --per-day 8 --seed 1]
