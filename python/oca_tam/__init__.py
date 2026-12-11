# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""OCA TAM (Open Crypto Analysis Technical Analysis Model), Datareel Software Development.

The best 10 crypto swing trades: coins to buy and hold for days, weeks, possibly months. Scores the 100 most
traded Coinbase USD coins (no stablecoins or wrapped tokens) on daily bars: trend, momentum against BTC, the
setup (a pullback to the 21 day EMA or a breakout) and room to the next resistance. Each pick gets a dated
plan: an entry zone with a buy-by time, two average-down levels, three sell points with expected dates, a
stop, a time stop and sell warnings, followed hour by hour until it closes. Watch lists under
profiles/<user> get the same analysis. Writes under ~/oca_data/screeners/tam.

The plan engine, pages and data cache are shared with OCA FAM (python/oca_hold).

NOTICE: Output is a rules based estimate from public market data. It is not financial advice.
"""

__version__ = "1.0.0"
