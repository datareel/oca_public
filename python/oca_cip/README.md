# oca_cip

OCA CIP (Coins In Play): every Coinbase coin quoted in USD is screened, the most active are analyzed on 30 days of
hourly bars, and the day trade top 10 is written with buy, add, stop and four targets, each timed to the coin's peak
hours (the plan day ends at the 23:55 ET flatten). Ported from open_crypto unchanged except for the data layer:
`market.py` gives the CIP code open_crypto's market names on top of oca_apis and oca_market. Validation and
confidence replay each listed day the way the trader trades it (oca_trader's strategy and fees).

| | |
|---|---|
| Status | being built (phase 3) |
| Language | Python 3.9+ (pandas, numpy) |
| Runs from | `python3 -m oca_cip [options]` (PYTHONPATH from bash/env/set_vars.sh); no cron yet |
| Reads | oca_apis providers through oca_market's bar store |
| Writes | `$OCA_DATA/screeners/cip/` (reports/, watchlists/, css/, validation/), `$OCA_DATA/var/oca_market/`, `$OCA_DATA/logs/` |
| Databases | CIP run DB (CipRun > ScanRow > ListPick > PickOutcome) is oca_prod's; the CSV outputs are its input |
| Production version | oca_prod cpp/oca_cip_run |
| Development version | open_crypto python/oca_cip/oca_cip (reference only) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package, its description and version |
| __main__.py | `python3 -m oca_cip`: one CIP run |
| cli.py | the command line options, exit codes (0 ok, 1 failed, 2 partial, 3 busy, 64 usage) |
| confidence.py | the confidence model from the validation learning files |
| config.py | Settings (every screen and score default) and Paths (the screeners/cip layout) |
| daytrade.py | the day trade score, collapse warnings, plan levels, the 24 hour block levels, the trading day |
| htmlkit.py | HTML helpers and the page style |
| indicators.py | SAR, MACD, ADX, RSI, EMA, ATR and VWAP on hourly bars |
| logsetup.py | the run log and the per-coin loggers |
| market.py | open_crypto's market names (MarketData, peak_hours, sessions, sentiment) on oca_apis + oca_market |
| marketdata.py | the Provider the run uses: snapshot, hourly bars, books, Fear & Greed; daily bars by ET day |
| pipeline.py | one CIP run: universe, analysis, day trade list, gainers, peak hours, every output file |
| public.py | the open website's copies: OCA's own analysis only, never a vendor price or volume |
| report.py | the CIP report pages, gainers and peak-hours pages |
| report_validation.py | the validation and confidence pages |
| signals.py | measures, the CIP score, direction votes, the watch plan |
| storage.py | atomic writes, the run lock, pruning old runs |
| summary.py | the day trade summary: the 24 hour timeline and the levels grid |
| universe.py | the candidate list: floors, stablecoins and wrapped tokens out, the pre-screen score, gainers |
| validate.py | replays a past day's list on its real bars as the trader would trade it (`--validate`) |

## Directories

| Directory | What it is for |
|---|---|
| static/ | the page style sheet and icon |
| tests/ | open_crypto's CIP and public-page tests as unittest, on made-up data |

## Build and test

    automate/tests/run_tests.sh oca_cip
    . bash/env/set_vars.sh && python3 -m oca_cip --help
