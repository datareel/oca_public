# providers

Market data providers. Each returns oca_apis.records rows with `source` set to its name. Coinbase is the primary
source and the venue OCA trades on; Kraken (candles, book, ticker) and CoinGecko (products, market cap, supply) are
backups and data only, never brokers. All use public endpoints: no key is needed.

| | |
|---|---|
| Status | being built (phase 2) |
| Language | Python 3.9+ (standard library) |
| Reads | api.coinbase.com (Advanced Trade public market endpoints), api.kraken.com, api.coingecko.com |
| Production version | oca_prod cpp/oca_apis |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| base.py | the Provider interface, ProviderError and NotProvided |
| coinbase.py | Coinbase products (with status flags and increments), futures (contract size, expiry, funding, margin rates), candles (split at 350), book, ticker |
| coingecko.py | CoinGecko markets (market cap, supply, ATH; repeated symbols keep the biggest) and the products backup |
| kraken.py | Kraken candles (2 h and 6 h built from 1 h), book and ticker |
| prod_cache.py | PROD's downloaded market data, read only (DEV when PROD downloads): products, candles, books, futures |
| registry.py | MarketData: the fallback order per kind of data from settings `data_api`, `last_sources` |
