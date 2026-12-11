# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The news API stack (owner 11/18: "for the crypto news feed we will need a new API stack"; "in OCA we need crypto news"),
built like the market data providers: every source is a NewsProvider returning NEWS_ITEM records, named by settings
(`news_api`), with per-host rate budgets, keys from oca_apis.keys, health per provider, and a registry that reads them
all. The same names as oca_prod's C++ news stack.

  base.py         NewsProvider, NEWS_ITEM, NotConfigured
  feeds.py        RSS 2.0 / Atom and Statuspage parsers
  providers.py    the providers: crypto news sites (RSS), exchange status pages, crypto items of the SEC press
                  releases, and the keyed APIs CryptoPanic and CryptoCompare (off without a key)
  registry.py     NewsData: read every configured provider, items + a status line per provider
"""
