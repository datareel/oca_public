# oca_fam

OCA FAM: the best 10 long holds (months or years): the top 100 by CoinGecko market cap on Coinbase, scored for quality, value (ATH drawdown, Mayer multiple) and health (50 week average, weekly RSI). Each pick gets a dated plan from the oca_hold engine, followed hour by hour until it closes. Watch
lists under profiles/<user> get the same analysis. Ported from open_crypto python/oca_fam unchanged except the
imports.

| | |
|---|---|
| Status | being built (phase 5) |
| Language | Python 3.9+ (pandas) |
| Runs from | `python3 -m oca_fam [options]` (no cron yet) |
| Reads | through oca_hold (Coinbase snapshot and candles, CoinGecko facts, Fear & Greed) |
| Writes | `$OCA_DATA/screeners/fam/`, `$OCA_DATA/profiles/<user>/reports/fam/` |
| Production version | oca_prod cpp/oca_hold (FAM model) |
| Development version | open_crypto python/oca_fam (reference only) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package, its description and version |
| __main__.py | `python3 -m oca_fam` |
| cli.py | the command line (oca_hold's, with the FAM model) |
| model.py | FAMModel and FAMSettings: the pool, the score, the plan levels and the warnings |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | open_crypto's FAM tests on the made-up market (oca_hold/tests/hold_fakes.py) |
