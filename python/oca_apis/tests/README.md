# tests

oca_apis unit tests. Every vendor reply is made up in the vendor's shape (fakes.py); no test uses the network or
recorded vendor data.

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| fakes.py | a URL-routing fake getter and made-up Coinbase, Kraken and CoinGecko replies |
| test_brokers.py | the live gate, order checks, Coinbase product rules, request bodies, error mapping, read side |
| test_http_keys.py | retries, error kinds, no URL in errors, rate budget, env-only key lookup (no key files), GROUPS = the drsecrets.sh map, status names only, set_key value on stdin only |
| test_news_api.py | the news providers: SEC crypto filter, keyed APIs and their keys, the registry's status per provider |
| test_prod_cache.py | reading PROD's cache; read-only DEV never calls a vendor whatever the caller asks |
| test_providers.py | each provider's parsing and layouts, the fallback registry, records helpers |
