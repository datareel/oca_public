# oca_news

Crypto news for the OCA models, read through the news API stack (oca_apis/news: crypto news sites, the Coinbase and
Kraken status pages, the SEC's crypto press releases, and CryptoPanic / CryptoCompare once their keys are set),
headlines and links only, never article text. Each headline is matched to Coinbase
coins, rated by plain rules (tone, weight, the words that set it) and stored by OCA day; the hot list is the last
24 hours per coin. News learning records, for every coin that moved 15% or more in 24 hours, what the news said
before it. Rules based; not advice.

| | |
|---|---|
| Status | being built (phase 8) |
| Language | Python 3.9+ (standard library) |
| Runs from | `python3 -m oca_news fetch | hot | learn` (no cron yet) |
| Reads | the news API stack (settings `news_api`), Coinbase products (coin names; fetch falls back to CoinGecko, then market_follow's newest var/oca_market/products snapshot, then stores the headlines unmatched: the 12/23 simulator night) |
| Writes | `$OCA_DATA/var/oca_news/<day>.jsonl`, `$OCA_DATA/var/oca_news/learn/<day>.jsonl`, `var/oca_news/sources_status.json` (temporary; the durable copy is oca_prod's News DB) |
| Databases | News DB (NewsDay > NewsItem, HotEntry) and News learning DB (RunnerCase), fed by `python3 -m oca_db feed news` |
| Production version | oca_prod cpp/oca_news_db |
| Development version | osa_public python/osa_news (the model) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package and its map |
| __main__.py | `python3 -m oca_news` |
| cli.py | fetch, hot, breaking (breaking.json, ALERT lines), learn |
| learn.py | runner and dump cases with the news before them, and the summary by tag |
| match.py | headline -> coins: capital symbols, names, aliases; common words need a $ or the symbol |
| rating.py | the rules: bearish (hack, delisting, insolvency, legal, outage, selloff, unlock) and bullish (listing, ETF, adoption, rally, upgrade) |
| sources.py | the old names over the news API stack (fetch_all, the parsers) |
| store.py | the day store (each headline once), recent headlines, the hot list, breaking (the strong headlines of the last minutes, market_wide, the alert picks) |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | made-up feeds only |
