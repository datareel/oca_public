# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The setup catalog on hourly bars (columns Open, High, Low, Close, Volume; a US Eastern DatetimeIndex). The day VWAP
resets at 00:00 ET (the OCA day); ATR is the mean hourly range of the 14 bars before.

  flush_reclaim     a bar's low 1.5 ATR or more under the day VWAP (the flush), then within 6 bars a close back above
                    VWAP (the reclaim). Entry: the reclaim close; stop: the flush low; target: entry + (entry - stop)
  vwap_hold_break   3 or more bars in a row closing above VWAP with their lows within 0.5 ATR of it (the hold), then a
                    close above the hold's high (the break). Entry: the break close; stop: the hold's low
  range_breakout    a close above the prior 7 day high on 2x the average volume. Entry: the close; stop: 1.5 ATR under
  flush             one bar falling 3 ATR or more open to low (a forced-selling bar). Entry: its close; stop: its low
                    less 0.5 ATR (does buying the flush itself work?)
Each detection: setup, time (bar start, UTC ISO), entry, stop, target, atr, vwap, notes.
"""

from __future__ import annotations

import numpy as np
import pandas as pd

ATR_BARS = 14
SETUPS = ('flush_reclaim', 'vwap_hold_break', 'range_breakout', 'flush')
WORDS = {'flush_reclaim': 'a flush under VWAP, then the reclaim', 'vwap_hold_break': 'a hold at VWAP, then the break',
         'range_breakout': 'a 7 day breakout on volume', 'flush': 'a forced-selling bar'}


def day_vwap(df: pd.DataFrame) -> pd.Series:
    tp = (df['High'] + df['Low'] + df['Close']) / 3
    vol = df['Volume'].clip(lower=0)
    day = pd.Series(df.index.date, index=df.index)
    return (tp * vol).groupby(day).cumsum() / vol.groupby(day).cumsum().replace(0, np.nan)


def detect(df: pd.DataFrame) -> list[dict]:
    if df is None or len(df) < ATR_BARS + 10:
        return []
    df = df.sort_index()
    vwap = day_vwap(df)
    atr = (df['High'] - df['Low']).shift(1).rolling(ATR_BARS).mean()
    vol_avg = df['Volume'].shift(1).rolling(24 * 7, min_periods=48).mean()
    high7 = df['High'].shift(1).rolling(24 * 7, min_periods=48).max()
    o, h, l, c, v = (df[k].to_numpy() for k in ('Open', 'High', 'Low', 'Close', 'Volume'))
    W, A, VA, H7 = vwap.to_numpy(), atr.to_numpy(), vol_avg.to_numpy(), high7.to_numpy()
    times = df.index
    out = []

    def add(i, setup, entry, stop, target, note):
        if not (entry > stop > 0):
            return
        out.append({'setup': setup, 'i': i, 'time': times[i].tz_convert('UTC').strftime('%Y-%m-%dT%H:%M:%SZ'),
                    'entry': float(entry), 'stop': float(stop), 'target': float(target), 'atr': float(A[i]),
                    'vwap': float(W[i]) if W[i] == W[i] else None, 'note': note})

    last_flush = -99
    for i in range(ATR_BARS + 1, len(df)):
        a = A[i]
        if not (a > 0) or W[i] != W[i]:
            continue
        same_day = lambda j: times[j].date() == times[i].date()   # noqa: E731
        # flush
        if o[i] - l[i] >= 3 * a:
            add(i, 'flush', c[i], l[i] - 0.5 * a, c[i] + (c[i] - (l[i] - 0.5 * a)), 'fell %.1f ATR' % ((o[i] - l[i]) / a))
        # flush_reclaim: a flush bar within the last 6 bars (same day), this bar the first close back above VWAP
        for j in range(max(last_flush + 1, i - 6), i):
            if same_day(j) and A[j] > 0 and W[j] == W[j] and W[j] - l[j] >= 1.5 * A[j]:
                if c[i] > W[i] and all(c[k] <= W[k] for k in range(j, i)):
                    low = l[j:i + 1].min()
                    add(i, 'flush_reclaim', c[i], low, c[i] + (c[i] - low), 'flush %d bars before' % (i - j))
                    last_flush = i
                break
        # vwap_hold_break: bars i-k..i-1 hold above VWAP, this bar closes above their high
        k = 0
        while i - k - 1 >= 0 and same_day(i - k - 1) and c[i - k - 1] > W[i - k - 1] \
                and l[i - k - 1] - W[i - k - 1] <= 0.5 * a and k < 8:
            k += 1
        if k >= 3:
            hold_hi, hold_lo = h[i - k:i].max(), l[i - k:i].min()
            if c[i] > hold_hi and c[i - 1] <= hold_hi:
                add(i, 'vwap_hold_break', c[i], hold_lo, c[i] + (c[i] - hold_lo), 'held %d bars' % k)
        # range_breakout
        if H7[i] == H7[i] and VA[i] == VA[i] and c[i] > H7[i] and c[i - 1] <= H7[i] and v[i] >= 2 * VA[i]:
            add(i, 'range_breakout', c[i], c[i] - 1.5 * a, c[i] + 3 * a, 'volume %.1fx' % (v[i] / VA[i]))
    return out
