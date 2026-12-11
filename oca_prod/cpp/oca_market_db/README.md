# oca_market_db

The OCA market object database: MarketDay > CoinDay > CandleSet / BookSnapshot / PeakProfile, one database day per
OCA day. Filled from the bar cache oca_public (and later oca_prod's own fetcher) writes, or from JSONL objects;
exported nightly as text, the master copy.

| | |
|---|---|
| Status | built and tested; market_import (00:05) and market_follow (every 5 min) are oca_cip_manager jobs |
| Language | C++17 |
| Builds | `oca_market_db`, `oca_market_follow` -> cpp/bin |
| Runs from | automate/oca_run.sh market_import / market_follow (oca_cip_manager), or by hand |
| Reads | `$OCA_DATA/var/oca_market/` (the bar cache), JSONL files, export files |
| Writes | `$OCA_DATA/db/market/oodb/YYYY/MM/DD/`, `$OCA_DATA/db/market/export/YYYY/MM/DD.txt`; `$OCAvar/oca_market/` (market_follow; regime.json + regime_history.jsonl from oca_regime) |
| Databases | market: cpp/oca_db/FORMAT.md |
| Development version | oca_public python/oca_market (bars.py, peak_hours), python/oca_apis/records.py |

## Files

| File | What it is for |
|---|---|
| market_objects.h | the five classes, their narratives and event ids |
| oca_market_db.cpp | the program: --import-cache, --import-jsonl, --export, --import, --check, --show |
| oca_market_follow.cpp | the market download pass the CIP manager runs every 5 min: products, current-day candles (and yesterday's finished), books, futures |
| oca_regime.cpp | the crypto market regime command: refresh (live or --replay) / show |
| regime.h | the regime: BTC drawdown from its 365 day high -> bull / correction / bear (sticky until over a rising SMA 200) / winter (under a falling SMA 200 and 50%+ under the 1460 day cycle high or 60 days of bear: v2 11/24), cycle high, days to the halving, SMA cross, changes, Fear & Greed, dominance, perp funding; etc/oca_regime.json; regime.json + regime_history.jsonl |
| trade_prints.h | the summary of a coin's last 100 public trades (n, span, buy share, median size, the most common size's share, the share under $50): bot or human signs; market_follow appends one line per top 10 coin to var/oca_market/trades/<day>/<P>.jsonl (11/24) |
| trade_prints_test.cpp | trade_prints.h on a trades file (automate/tests/trade_prints_parity.py) |

## Build and test

    cmake --build cpp/build --target oca_market_db
    OCA_DATA=<scratch> cpp/bin/oca_market_db --day 2026-11-17 --import-cache
    OCA_DATA=<scratch> cpp/bin/oca_market_db --day 2026-11-17 --check

## Notes

Two book snapshots of one product in the same second share an event id: the second is skipped.
