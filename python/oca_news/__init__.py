# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_news: crypto news for the OCA models. Free sources only (RSS feeds of crypto news sites and Coinbase's own status
page), headlines and links only (never article text), matched to Coinbase coins, rated by plain rules, kept by OCA day.

  sources.py   the source list and the readers (RSS 2.0 / Atom, Statuspage incidents JSON)
  match.py     headline -> coins (symbols and names from the Coinbase products; ambiguous words need the symbol)
  rating.py    rules: what a headline says (hack, delisting, outage, lawsuit, ETF, listing, partnership ...) -> a
               tone (bearish / bullish / neutral), a weight 1-3 and the words that set it
  store.py     $OCA_DATA/var/oca_news/<day>.jsonl (NewsItem rows, one per headline), the hot list per coin
  learn.py     news learning: what the news looked like in the 24 hours before a coin's big move (RunnerCase)
  cli.py       python3 -m oca_news fetch | hot | learn

The news and news learning databases (classes 60-89) are oca_prod's; oca_db feeds them. Rules based, not advice.
"""
