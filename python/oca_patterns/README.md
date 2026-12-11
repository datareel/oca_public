# oca_patterns

Repeating setups on hourly Coinbase bars and what happened after each (the owner: patterns repeat, predictions don't;
buy at VWAP only after a hold-and-break, else wait for the flush under VWAP and buy the reclaim). Detections and
measured outcomes only.

| | |
|---|---|
| Status | being built (phase 8b) |
| Language | Python 3.9+ (pandas, numpy) |
| Runs from | `python3 -m oca_patterns study [--coins 40] [--days 30]` (no cron yet) |
| Reads | hourly bars through oca_market's bar store, Coinbase products |
| Writes | `$OCA_DATA/var/oca_patterns/study.json`, `detections.jsonl` |
| Databases | Patterns DB (PatternDay > PatternDetection > PatternOutcome) via oca_db feeds/patterns.py |
| Production version | oca_prod (patterns ingest, to be ported) |
| Development version | osa_public python/osa_sip/osa_sip/patterns (the model) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package and its map |
| __main__.py | `python3 -m oca_patterns` |
| cli.py | study: detect, measure, summarize, write |
| outcome.py | a detection's 4 and 12 hour returns, worst and best move, target or stop first |
| setups.py | the catalog (flush_reclaim, vwap_hold_break, range_breakout, flush), day VWAP and ATR, the detector |
| study.py | detections + outcomes across coins, summaries per setup and BTC regime, plain-words lines |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | made-up bars for each setup, the study and the database feed |
