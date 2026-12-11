# oca_tam

OCA TAM: the best 10 crypto swing trades (buy and hold for days, weeks, possibly months): the 100 most traded Coinbase USD coins scored on daily bars for trend, momentum against BTC, the setup (a pullback to the 21 day EMA or a breakout) and room to resistance. Each pick gets a dated plan from the oca_hold engine, followed hour by hour until it closes. Watch
lists under profiles/<user> get the same analysis. Ported from open_crypto python/oca_tam unchanged except the
imports.

| | |
|---|---|
| Status | being built (phase 5) |
| Language | Python 3.9+ (pandas) |
| Runs from | `python3 -m oca_tam [options]` (no cron yet) |
| Reads | through oca_hold (Coinbase snapshot and candles, Fear & Greed) |
| Writes | `$OCA_DATA/screeners/tam/`, `$OCA_DATA/profiles/<user>/reports/tam/` |
| Production version | oca_prod cpp/oca_hold (TAM model) |
| Development version | open_crypto python/oca_tam (reference only) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package, its description and version |
| __main__.py | `python3 -m oca_tam` |
| cli.py | the command line (oca_hold's, with the TAM model) |
| model.py | TAMModel and TAMSettings: the pool, the score, the plan levels and the warnings |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | open_crypto's TAM tests on the made-up market (oca_hold/tests/hold_fakes.py) |
