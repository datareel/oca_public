# news

The news API stack (owner 11/18: a new API stack for the crypto news feed, crypto news), built like the market data
providers: each source is a NewsProvider returning NEWS_ITEM rows (headline and link only), named by settings
`news_api`, with a rate budget per host and keys from oca_apis.keys; NewsData reads them all and reports each
provider's status. The same names as oca_prod's C++ news stack.

| | |
|---|---|
| Status | being built |
| Language | Python 3.9+ (standard library) |
| Reads | CoinDesk, Cointelegraph, Decrypt, The Block, CryptoSlate, Blockworks, DL News, BeInCrypto and Bitcoin Magazine RSS; status.coinbase.com and status.kraken.com incidents; SEC press releases (crypto items); CryptoPanic and CryptoCompare with a key |
| Production version | oca_prod cpp/oca_apis (news) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package and its map |
| base.py | NewsProvider, the NEWS_ITEM layout, NotConfigured |
| feeds.py | RSS 2.0 / Atom and Statuspage parsers, dates, ids |
| providers.py | every provider and build(name) |
| registry.py | NewsData: fetch all configured providers, status per provider |
