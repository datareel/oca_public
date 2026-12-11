# oca_apis

The OCA API stack: every call to a data provider or a broker goes through here. Models and traders name a
provider or broker by settings (`data_api`, `api`), never a vendor module. Standard library only.

| | |
|---|---|
| Status | being built (phase 2) |
| Language | Python 3.9+ (standard library) |
| Runs from | imported by oca_market, the models and the traders |
| Reads | the vendors' public market data endpoints; API keys from the environment (the EPDB secrets database through automate/oca_keys.sh) |
| Production version | oca_prod cpp/oca_apis (same names, settings keys and record layouts) |
| Development version | open_crypto python/get_market_data (reference only) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package and its map |
| http.py | JSON over HTTPS, retries, error kinds (rate_limit, timeout, network, server, client, parse), per-host rate budgets; never logs a URL or a header |
| keys.py | API keys from the environment only, filled from the EPDB secrets database by automate/oca_keys.sh (no key files); `status` (names only), `set VAR` (hidden prompt, dry run unless --apply); GROUPS = drsecrets.sh map |
| records.py | the shared record layouts (PRODUCT, CANDLE, BOOK, TICKER, FUTURE), granularities, stablecoins, book metrics |

## Directories

| Directory | What it is for |
|---|---|
| brokers/ | the broker interface, Coinbase order rules, the Coinbase broker (recorded replies only here), the live gate |
| news/ | the news API stack: crypto news providers (RSS sites, exchange status pages, SEC crypto items, keyed CryptoPanic / CryptoCompare) and their registry |
| providers/ | market data providers (coinbase, kraken, coingecko) and the fallback registry |
| tests/ | unit tests on made-up replies (no network) |

## Build and test

    automate/tests/run_tests.sh oca_apis
