# oca_apis

The OCA API stack in C++: the market data providers (Coinbase first, Kraken and CoinGecko as backups, the order
from the settings key `data_api`), the HTTPS client with per-host rate budgets and retries, the bar cache, and the
records written exactly as oca_public's Python writes them (`json.dumps` with Python's float repr, ensure_ascii,
key order, NaN; Python's compensated `sum()`), so both sides' files are byte-equal. Brokers (Coinbase spot and
futures, the virtual broker) come with the trader step.

| | |
|---|---|
| Status | built and tested (step 2); nothing runs it by cron yet |
| Language | C++17, header only (oca_fetch and oca_apis_test are the programs) |
| Builds | `oca_fetch` -> cpp/bin/oca_fetch, `oca_apis_test` -> cpp/bin/oca_apis_test |
| Runs from | by hand (the CIP run and the managers will call it) |
| Reads | public market data endpoints (no keys), `$OCA_DATA/etc/oca_settings.json` (data_api), the bar cache |
| Writes | `$OCA_DATA/var/oca_market/candles/<GRANULARITY>/<day>/<PRODUCT>.jsonl`, `books/<day>/<PRODUCT>.jsonl`, `products/<day>.jsonl` (with --save) |
| Development version | oca_public python/oca_apis (http.py, records.py, providers/), python/oca_market/bars.py |

## Files

| File | What it is for |
|---|---|
| bars.h | the bar store: closed OCA days cached, today fetched fresh; book and product snapshots appended |
| cdp_auth.h | Coinbase CDP keys (the trade key: env or chmod 600 file, never the view-only key file) and the request JWT, ES256 or EdDSA, OpenSSL |
| cdp_jwt_test.cpp | prints the JWT for a test key (automate/tests/cdp_jwt_check.py checks it with PyJWT) |
| http.h | libcurl GET with retries, error kinds (rate_limit, timeout, network, server, client, parse), RateBudget, urlencode, get_raw (one GET of any body) |
| news.h | the crypto news API stack: RSS / Atom and Statuspage parsers (expat), the 14 providers, keys, NewsData with status rows |
| oca_apis_test.cpp | built-in checks, `--repr FILE` (float repr parity), `--replay DIR` (providers on recorded vendor answers) |
| oca_fetch.cpp | the command line: products, candles, book, ticker, markets as JSONL; --save to the cache |
| oca_news_fetch.cpp | one read of the news providers as JSONL NEWS_ITEM rows, status rows; --replay for tests |
| py_fmt.h | Python number formatting (f-strings, %, thousands, g), round(), the builtin sum() of ints and floats |
| providers.h | Coinbase, Kraken, CoinGecko and the MarketData registry (fallback order, last_sources) |
| pyobj.h | a Python value tree (dicts in order, int vs float, NaN) for the ledger, account and kill files |
| py_json.h | Python's json.dumps, repr(float), float(str) and sum() in C++ |
| records.h | the PRODUCT, CANDLE, BOOK and TICKER layouts, granularities, stablecoins, book_metrics, UTC ISO times |

## Build and test

    cmake --build cpp/build --target oca_fetch oca_apis_test
    cpp/bin/oca_apis_test
    automate/tests/apis_parity.py --public <oca_public>/python --out <scratch> --record   # asks the vendors once
    automate/tests/apis_parity.py --public <oca_public>/python --out <scratch>            # replays the answers

## Notes

Parity 11/18: 986 records (Coinbase products, 1 h and 1 m candles, book, ticker; Kraken 1 h and 6 h candles, book,
ticker; CoinGecko markets) byte-equal to oca_public's providers on the same recorded answers; 19,999 random floats
written as Python's repr; two live 15-minute bar cache day files byte-equal to oca_public's BarStore.
