# oca_regression

How far the CIP picks and the trader miss, and the bounded corrections that close the gap: OSA's regression carried
over to crypto, with the day's time blocks (Asia, Europe, US, US evening, Asia evening) in place of the stock sessions.
Corrections are measured errors of a repeating setup, shrunk by n / (n + 20) and capped; they are never a price
forecast. Nothing applies them to a live list: dev cores and the backtest use them until the owner turns them on.

| | |
|---|---|
| Status | being built (phase 7) |
| Language | Python 3.9+ (standard library) |
| Runs from | `python3 -m oca_regression fit cip|trader`, `show`, `backtest` (no cron yet) |
| Reads | `$OCA_DATA/screeners/cip/validation/learning.jsonl`, `learning_blocks.jsonl`; `$OCA_DATA/trading/coinbase/<mode>/*.jsonl` |
| Writes | `$OCA_DATA/var/oca_regression/<model>/corrections.json` (+ history/); owner overrides in `$OCA_DATA/db/regression/<model>/` |
| Databases | Regression DB (RegressionFit, CoreCompare) is oca_prod's |
| Production version | oca_prod cpp/oca_regression_fit |
| Development version | osa_public python/osa_sip/osa_sip/regression (the model) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package and its map |
| __main__.py | `python3 -m oca_regression` |
| apply.py | a fit applied to one pick: the capped score adjustment and the level factors |
| backtest.py | walk-forward: fit on the days before, correct the day, compare how raw and corrected scores sort the results |
| cip_model.py | the CIP fit: list score bias, feature ridge regression, level factors, block offsets, findings |
| cli.py | fit, show, backtest |
| human.py | the owner's control of the CIP corrections (db/regression/cip/human.json: apply, strength, freeze; frozen.json): the trader applies them to its plan rows only when turned on |
| store.py | corrections files (whole writes, max age), shrink, clamp, ridge, findings |
| trader_model.py | the trader's record by exit mode, entry mode and weekday / weekend |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | unit tests on made-up validation records |
