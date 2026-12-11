# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_regression: how far the CIP picks and the trader miss, and the bounded corrections that close the gap (OSA's
regression carried over to crypto: the day's time blocks in place of the pre / regular / after-hours sessions).

  store.py         corrections files, statistics (shrink, clamp, ridge), findings
  cip_model.py     the CIP regression from the validation learning files
  trader_model.py  the trader regression from the trader ledgers (entry and exit modes, weekends, peak hours)
  apply.py         a fit applied to a day trade list (dev cores; production uses it only when the owner says so)
  cli.py           python3 -m oca_regression fit | show | apply | backtest
"""
