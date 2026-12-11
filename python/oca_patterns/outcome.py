# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The outcome of a detection from the bars after it: the return at 4 and 12 hours from the entry close, the worst
(MAE) and best (MFE) move within 12 hours, and whether the target came before the stop (a bar touching both counts as
the stop). None until 12 bars have closed after it.
"""

from __future__ import annotations

HOURS = (4, 12)


def outcome(df, det, horizon=12):
    i = det['i']
    if i + horizon >= len(df):
        return None
    after = df.iloc[i + 1:i + 1 + horizon]
    e = det['entry']
    res = {'ret_4h': float(df['Close'].iloc[i + 4] / e - 1), 'ret_12h': float(df['Close'].iloc[i + horizon] / e - 1),
           'mae': float(after['Low'].min() / e - 1), 'mfe': float(after['High'].max() / e - 1), 'first': 'neither'}
    for _, b in after.iterrows():
        if b['Low'] <= det['stop']:
            res['first'] = 'stop'
            break
        if b['High'] >= det['target']:
            res['first'] = 'target'
            break
    return res
