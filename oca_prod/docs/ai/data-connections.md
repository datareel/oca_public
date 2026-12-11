# Data connections

Rules: [AGENTS.md](../../AGENTS.md) section 1 (rule 2: never print a key). References:
[../../cpp/oca_apis/README.md](../../cpp/oca_apis/README.md), [../../automate/README.md](../../automate/README.md).

OCA runs with **no keys at all**: Coinbase public market data, Kraken as the backup and the free RSS news feeds
need none. Keys only add sources (CoinGecko market caps, keyed news), AI agent cores and, on the production core,
Coinbase account reads.

## 1. Market data

| Provider | Key | Used for |
|---|---|---|
| Coinbase Advanced Trade, public endpoints | none | products, candles, order books, tickers: the main source |
| Kraken public | none | the keyless backup for candles, books, tickers |
| CoinGecko | optional `COINGECKO_API_KEY` (demo key) | products backup, market caps and supply (`oca_fetch markets`), the market regime |

The order per data kind comes from the `data_api` object of `$OCA_DATA/etc/oca_settings.json`, for example
`{"data_api": {"candles": ["coinbase", "kraken"]}}`; without it the built-in order above applies. Only `coinbase`,
`kraken` and `coingecko` are accepted. Try a connection without changing anything:

    cpp/bin/oca_fetch ticker --product BTC-USD
    cpp/bin/oca_fetch candles --product BTC-USD --granularity ONE_HOUR --days 1 --order kraken
    cpp/bin/oca_fetch markets --top 20                 # CoinGecko; works keyless at a lower rate limit

Exit 0 means data came back, 1 means every provider failed (network, rate limit), 2 bad arguments.

## 2. News

| Provider | Key | Kind |
|---|---|---|
| coindesk, cointelegraph, decrypt, theblock, cryptoslate, blockworks, dlnews, beincrypto, bitcoinmagazine | none | RSS / Atom feeds |
| coinbase_status, kraken_status | none | the exchanges' status pages |
| sec_crypto | none | SEC regulatory news |
| cryptopanic | `CRYPTOPANIC_API_KEY` | keyed news API |
| cryptocompare | `CRYPTOCOMPARE_API_KEY` | keyed news API |

The list comes from `news_api` in the settings file. A keyed source without its key reports "not configured" and
the run goes on with the others.

    cpp/bin/oca_news_fetch --names coindesk,coinbase_status > /tmp/news.jsonl   # one read, status on stderr
    automate/oca_run.sh news                                                    # the job: fetch, score, feed

## 3. Keys

A program reads `<NAME>_API_KEY` from its environment first, else from OCA's encrypted key store. No plain key
file. Give it the key one of these ways:

1. **OCA's encrypted key store** (the default for a new install): `cpp/bin/oca_keys`, an EPDB database
   `~/.config/oca/keys/oca_keys.ehd` with password, key file, RSA, smart card, command or KMS / vault unlock; set up
   in [keys.md](keys.md), reference [../keys.md](../keys.md). `cpp/bin/oca_keys source` tells where each key comes
   from.
2. **The node's secrets database script**: `automate/drsecrets.sh` keeps keys in an EPDB database
   (`~/.drsecrets`, encrypted; DataReel's EPDB and fcrypt tools). Each job sources `automate/oca_keys.sh`, which
   exports only the groups the job needs. See the header of `automate/drsecrets.sh` for setup (`keygen-file`,
   `unlock`, `lock`).
3. **The environment** for a test by hand, with `OCA_KEYS_SKIP=1` so the jobs do not try the database.

| Group (`drsecrets.sh groups`) | Variables |
|---|---|
| coinbase | `COINBASE_API_KEY`, `COINBASE_API_SECRET` (account reads, production core) |
| coinbase-trade | `COINBASE_TRADE_API_KEY`, `COINBASE_TRADE_API_SECRET` (orders; production core only, never DEV cores; read by the broker code only) |
| crypto-news | `CRYPTOPANIC_API_KEY`, `CRYPTOCOMPARE_API_KEY` |
| coingecko | `COINGECKO_API_KEY` |
| coinmarketcap | `COINMARKETCAP_API_KEY` |
| freecryptoapi | `FREECRYPTOAPI_API_KEY` |
| gemini | `GEMINI_API_KEY` (the Gemini agent plug-in) |

**Trading keys.** The trade key (group coinbase-trade) is accepted for the user's own account, from the encrypted
store only (the secrets database's coinbase-trade group, or the keys store's coinbase-trade record), and used only when the live switch is up (`oca_trader live-switch preview|live --confirm ...`; see
[../LIVE_TRADING.md](../LIVE_TRADING.md)). Make it View + Trade only, transfers and withdrawals off. An agent never
reads a key value, even when asked: the person types it at `oca_keys set coinbase-trade` or
`automate/oca_set_trade_key.sh --apply`'s hidden prompts.
A flat key file is the person's own change in their own copy, made only after the warning in LIVE_TRADING.md
section 5.

Check without values:

    automate/drsecrets.sh status                       # unlocked? locked? files present?
    automate/drsecrets.sh check crypto-news coingecko  # which variables each group finds: names only

The person types keys into the database themselves. The agent never asks for a key's value in chat.

## 4. Other connections

| Connection | What | Where |
|---|---|---|
| OSA event bus | optional: share news and events with OSA (the stock side) on the same node | `OCA_OSA_BUS` |
| Website upload | the owner's site export (`site_export` job), off by default | `OCA_UPLOAD` |
| AI model backends | the AI agent cores | [ai-traders.md](ai-traders.md) |

## 5. Done when

`oca_fetch ticker` prints a row, `oca_run.sh news` writes today's news without an ERROR line, and
`drsecrets.sh check` lists every variable the person meant to set.
