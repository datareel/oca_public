# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The plan engine of OCA TAM (swing trades) and OCA FAM (long holds), shared by both models.

A model (python/oca_tam, python/oca_fam) scores coins and proposes levels. This package turns the levels into
a dated plan (an entry zone with a buy-by time, average-down levels, sell points with expected dates, a stop,
time limits), keeps every plan in a plan book, follows it hour by hour on Coinbase bars (fills, sells, stop),
raises the model's sell warnings with the time they fired, and writes the pages:

  data.py      daily bars with an on-disk cache, hourly bars since a time, the daily / weekly close times
  plans.py     plan creation, tracking and the plan book
  profiles.py  profiles/<user>/watchlists/*.txt (the default user is opencrypto)
  report.py    the HTML pages (top 10, open plans, closed plans, watch lists)
  run.py       one model run: screen, analyze, top 10, plans, watch lists, files

NOTICE: Output is a rules based estimate from public market data. It is not financial advice.
"""
