# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""OCA FAM (Open Crypto Analysis Fundamental Analysis Model), Datareel Software Development.

The best 10 crypto long holds: coins to buy and hold for months or years. Scores the largest coins that trade
on Coinbase in USD (no stablecoins or wrapped tokens) on CoinGecko fundamentals (market cap rank, liquidity,
circulating against maximum supply, fully diluted value, years of history), value (how far under its all-time
high, the Mayer multiple) and long-term health (the 200 day and 50 week averages, weekly RSI, a year against
BTC). Each pick gets a dated plan: an accumulation zone with a buy-by time, two average-down levels, three sell
points with expected dates, a weekly-close stop, review dates and sell warnings, followed hour by hour until it
closes. Watch lists under profiles/<user> get the same analysis. Writes under ~/oca_data/screeners/fam.

The plan engine, pages and data cache are shared with OCA TAM (python/oca_hold).

NOTICE: Output is a rules based estimate from public market data. It is not financial advice.
"""

__version__ = "1.0.0"
