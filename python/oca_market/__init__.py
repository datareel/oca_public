# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_market: market data for the models, on top of oca_apis.

  bars.py        the bar store: candles cached by OCA day under $OCA_DATA/var/oca_market (temporary cache), filled
                 from oca_apis.providers with fallback; order book snapshots appended per day
  sessions.py    the 24/7 session labels (Asia, Europe, EU/US overlap, US, US evening, Weekend)
  peak_hours.py  each coin's 168-hour-of-week activity profile and its peak windows

The C++ twin is oca_prod cpp/oca_market (bar store as typed objects in the Market DB).
"""
