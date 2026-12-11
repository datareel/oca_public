# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Which peak_overlays layer the trader lays over its settings this pass (OSA's session overlays; oca_prod
cpp/oca_trader/peak_layer.h's twin). Crypto trades around the clock, so OCA's sessions are the market's peak hours
from the core's CIP market profile (screeners/cip/reports/cip_peak_hours.csv, written by the CIP run): an hour of
the week is a peak hour when its activity is at or above 1.2 (the peak windows' threshold).

  weekend   Saturday and Sunday ET, when the settings have a weekend layer
  peak      inside a market peak window
  shoulder  the hour before a peak window starts or the hour after it ends
  off_peak  every other hour

No profile (no file, no hour at or above the threshold): no layer. Rules-based research, not financial advice.
"""

from __future__ import annotations

import csv
import math

PEAK_LAYER_THRESHOLD = 1.2


def peak_activity(csv_path) -> list:
    """Activity per hour of the week (NaN where the profile has none) from cip_peak_hours.csv ([] without it)."""
    try:
        with open(csv_path, newline='') as f:
            rows = list(csv.reader(f))
    except OSError:
        return []
    if not rows:
        return []
    head = rows[0]
    if 'how' not in head or 'activity' not in head:
        return []
    ch, ca = len(head) - 1 - head[::-1].index('how'), len(head) - 1 - head[::-1].index('activity')
    act = [math.nan] * 168
    any_row = False
    for r in rows[1:]:
        if max(ch, ca) >= len(r) or not r[ch] or not r[ca]:
            continue
        try:
            how, v = int(r[ch]), float(r[ca])
        except ValueError:
            continue
        if not 0 <= how < 168:
            continue
        act[how] = v
        any_row = True
    return act if any_row else []


def peak_layer_for(activity, how: int, weekend_layer: bool) -> str:
    """The layer name for hour of the week `how` (0 = Monday 00:00 ET); '' without a profile."""
    if weekend_layer and how >= 5 * 24:
        return 'weekend'
    if len(activity) != 168:
        return ''

    def hot(h):
        v = activity[h % 168]
        return not math.isnan(v) and v >= PEAK_LAYER_THRESHOLD

    if not any(hot(h) for h in range(168)):
        return ''
    if hot(how):
        return 'peak'
    if hot(how + 1) or hot(how - 1):
        return 'shoulder'
    return 'off_peak'
