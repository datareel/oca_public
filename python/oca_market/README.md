# oca_market

Market data for the models: the bar store (candles cached by OCA day, book snapshots), the 24/7 session labels and
each coin's peak hours. Built on oca_apis; sessions.py and peak_hours.py are open_crypto's, ported unchanged.

| | |
|---|---|
| Status | being built (phase 2) |
| Language | Python 3.9+ (pandas for peak hours) |
| Runs from | imported by the models (CIP, TAM, FAM) and the traders |
| Reads | oca_apis providers; `$OCA_DATA/var/oca_market` |
| Writes | `$OCA_DATA/var/oca_market/candles/<GRANULARITY>/<day>/<product>.jsonl`, `books/<day>/<product>.jsonl`, `products/<day>.jsonl` (temporary cache; oca_prod `oca_market_db --import-cache` reads it) |
| Databases | Market DB (CoinDay > CandleSet / BookSnapshot / PeakProfile) is oca_prod's; this is its JSONL feed shape |
| Production version | oca_prod cpp/oca_market |
| Development version | open_crypto python/get_market_data/oca_market (reference only) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package and its map |
| bars.py | BarStore: whole past OCA days cached, today always fetched; book and product snapshots by day; to_frame |
| follow.py | market_follow: one download pass (products, current-day candles, top 10 books, futures) for read-only DEV and the models; only the primary_download repo |
| peak_hours.py | the 168-hour-of-week activity profile, market profile, peak windows, window status, heatmap |
| sentiment.py | the crypto Fear & Greed index (alternative.me, no key) |
| regime.py | the crypto market regime: BTC drawdown from its 365 day high (bull under 20%, correction 20-35%, bear 35%+, sticky until over a rising SMA 200; winter under a falling SMA 200 and 50%+ under the 1460 day cycle high or 60 days of bear: v2 11/24; etc/oca_regime.json, override), cycle high, days to the halving, SMA 50/200, 24 h / 7 d change, Fear & Greed, BTC dominance, perp funding; `refresh` after each market_follow (download repo), `show`; var/oca_market/regime.json + regime_history.jsonl; record only |
| trade_prints.py | the summary of a coin's last 100 public trades (bot or human signs); follow.py appends one line per top 10 coin to var/oca_market/trades/<day>/<P>.jsonl (11/24) |
| sessions.py | Asia / Europe / EU-US overlap / US / US evening / Weekend labels, hour of week |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | unit tests (made-up bars, scratch OCA_DATA) |

## Build and test

    automate/tests/run_tests.sh oca_market
