# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_cone: the crypto forecast cone, OSA's cone carried over to 24/7 hourly bars. For each CIP pick at the time its
list was made it gives a range of outcomes (10-90% and 25-75% bands and the median) at 1, 4 and 12 hours and at
the 23:55 ET flatten, from the coin's recent volatility, calibrated on what past picks did, with a lean by BTC's
24 hour regime only where a walk-forward backtest shows it beats the plain volatility cone. It measures how this
setup's outcomes spread; it is not a price prediction.

  spec.py     inputs, features, the cone's evaluation (the C++ twin: oca_prod cpp/oca_cone)
  fit.py      samples from archived CIP lists + hourly bars, the fit, the walk-forward backtest and head selection
  cli.py      python3 -m oca_cone fit | backtest | forecast
"""
