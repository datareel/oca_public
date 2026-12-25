# oca_news

OCA crypto news (owner 11/19: "In OCA we need crypt news"): every 15 minutes the news manager reads the crypto news
providers (cpp/oca_apis/news.h), rates each headline by the words it uses (tone, weight and the words that set it),
matches it to Coinbase coins, stores each headline once, keeps the 24 hour hot list, records the coins that moved 15%
in 24 hours with the news before them, and writes the News and News learning DB feeds. The twin of oca_public's
python/oca_news and oca_db/feeds/news.py (automate/tests/news_parity.py). Rule based: it measures past cases, it does
not predict. Headlines and links only.

| | |
|---|---|
| Status | step 10: built and parity-tested; started by oca_news_manager (the news job) |
| Language | C++17 |
| Builds | `oca_news` -> cpp/bin/oca_news |
| Runs from | automate/oca_run.sh news (fetch, learn, feed) every 15 min and breaking (fetch, breaking.json, alerts) every 5 min, or by hand: oca_news fetch / hot / breaking / learn / feed |
| Reads | the news providers, the Coinbase products snapshot (coin names and 24 hour changes; fetch falls back to CoinGecko, then market_follow's newest var/oca_market/products snapshot, then stores the headlines unmatched: the 12/23 simulator night) |
| Writes | `$OCA_DATA/var/oca_news/<day>.jsonl`, `learn/<day>.jsonl`, `sources_status.json`; `var/oca_db/news/`, `var/oca_db/news_learn/` feeds |
| Development version | oca_public python/oca_news |

## Files

| File | What it is for |
|---|---|
| news_store.h | ratings, the coin match, the store, the hot list, the breaking headlines (weight 2+, the last 2 hours, market_wide, the alert picks), the learning cases and summary, the News / News learning DB objects |
| oca_news.cpp | the program: fetch, hot, breaking, learn, feed |

## Build and test

    cmake --build cpp/build --target oca_news oca_news_fetch
    automate/tests/news_parity.py --public <oca_public>/python --dir <scratch> [--record]
