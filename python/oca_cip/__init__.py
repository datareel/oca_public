# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""OCA CIP (Open Crypto Analysis Coins In Play Model), Datareel Software Development.

Finds the coins traders are watching now: screens every Coinbase coin quoted in USD (Coinbase snapshot,
CoinGecko as the backup), pre-screens for dollar volume and movement, then scores the most active on
relative volume, the 24 hour and 4 hour move, hourly range, fresh Parabolic SAR, MACD, ADX and breakout
signals, and how close the coin is to its own peak-activity hours. Crypto trades 24/7, so the day trade
top 10 is planned for the US Eastern day with a daily flatten, and each pick carries its peak-hours
entry window. Writes CSV files, HTML reports and a watch list under ~/oca_data/screeners/cip.

NOTICE: Output is a rules based estimate from public market data. It is not financial advice.
"""

__version__ = "1.0.0"
