# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_patterns: repeating setups on hourly Coinbase bars and what happened after each (owner 11/05: "the patterns are
predictable and repeat all the time"; 11/12: buy at VWAP only after a hold-and-break, else wait for the flush below
VWAP and buy the reclaim). Detections and their measured outcomes, never forecasts.

  setups.py   the catalog and the detector (day VWAP, ATR) on one coin's hourly bars
  outcome.py  the outcome of a detection: return at 4 and 12 hours, the worst and best move, target before stop
  study.py    detections + outcomes across coins and days, summarized per setup and BTC regime
  cli.py      python3 -m oca_patterns study [--coins N] [--days D]
"""
