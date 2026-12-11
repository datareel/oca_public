# oca_analogs

Picks like this one: for a day trade pick, the nearest past validated picks by their standardized setup features and
how those picks did ("of the 10 most similar past picks, 4 won, average -0.8%"). It describes look-alike past cases;
it does not predict.

| | |
|---|---|
| Status | being built (phase 8b) |
| Language | Python 3.9+ (standard library) |
| Runs from | `python3 -m oca_analogs list | backtest` (no cron yet) |
| Reads | `$OCA_DATA/screeners/cip/validation/learning.jsonl`, `$OCA_DATA/screeners/cip/reports/cip_daytrade_top10.csv` |
| Production version | oca_prod (vector index on the CIP run DB, to be built) |
| Development version | osa_public python/osa_sip/osa_sip/analogs (the model) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| __main__.py | `python3 -m oca_analogs` |
| cli.py | list (the current picks' analogs), backtest |
| search.py | feature vectors, scales, nearest picks, the walk-forward check |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | made-up corpora |
