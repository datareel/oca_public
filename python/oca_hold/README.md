# oca_hold

The plan engine OCA TAM and OCA FAM share: candidate coins from the Coinbase snapshot, daily bars from a disk cache
(Coinbase ONE_DAY candles are UTC days; a daily bar closes at 00:00 UTC, shown in ET), a plan per pick (entry zone
and buy-by, two average-down levels, three sells with expected dates, stop, time stop, max hold), the plan book
followed hour by hour with WATCH / TRIM / SELL warnings, watch lists under profiles/<user>, and the pages. Ported from
open_crypto python/oca_cip/oca_cip/hold unchanged except the imports.

| | |
|---|---|
| Status | being built (phase 5) |
| Language | Python 3.9+ (pandas) |
| Runs from | imported by oca_tam and oca_fam |
| Reads | oca_cip.marketdata Provider (snapshot, daily and hourly candles, CoinGecko facts, Fear & Greed) |
| Writes | `$OCA_DATA/screeners/<tam|fam>/`, `$OCA_DATA/profiles/<user>/reports/<tam|fam>/`, `$OCA_DATA/proc/crypto_market_data/daily/` (bar cache) |
| Production version | oca_prod cpp/oca_hold |
| Development version | open_crypto python/oca_cip/oca_cip/hold (reference only) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| cli.py | the shared command line of TAM and FAM |
| data.py | HoldData: daily-bar cache, hourly bars since a time, UTC daily closes in ET, weekly bars |
| plans.py | plan creation, hour-by-hour tracking, warnings, time limits, the plan book |
| profiles.py | users' watch lists (profiles/<user>/watchlists) |
| public.py | the open website's copies (OCA's own analysis only) |
| report.py | the top 10, plan and watch-list pages |
| run.py | Runner and HoldModel: one TAM or FAM run end to end, the volume pool |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | the plan engine tests and the shared made-up market for TAM / FAM |
