# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Detections and outcomes across coins, summarized per setup and per BTC regime (BTC's 24 hour change at the detection:
down under -2%, up over +2%, else flat). A win is a 12 hour return over 0.2%. Bars come from oca_market's bar store.
"""

from __future__ import annotations

import datetime

from . import outcome as O
from . import setups

WIN = 0.002


def _mean(xs):
    xs = [x for x in xs if x is not None]
    return sum(xs) / len(xs) if xs else None


def collect(frames: dict, btc=None) -> list[dict]:
    rows = []
    for pid, df in frames.items():
        for d in setups.detect(df):
            res = O.outcome(df, d)
            if res is None:
                continue
            reg = 'btc_flat'
            if btc is not None and len(btc):
                t = df.index[d['i']]
                b = btc[btc.index <= t]
                if len(b) > 24:
                    ch = b['Close'].iloc[-1] / b['Close'].iloc[-25] - 1
                    reg = 'btc_down' if ch <= -0.02 else 'btc_up' if ch >= 0.02 else 'btc_flat'
            rows.append({**{k: v for k, v in d.items() if k != 'i'}, 'product_id': pid, 'regime': reg, **res})
    return rows


def summarize(rows):
    out = {}
    for s in setups.SETUPS:
        mine = [r for r in rows if r['setup'] == s]
        out[s] = _stats(mine)
        out[s]['by_regime'] = {g: _stats([r for r in mine if r['regime'] == g])
                               for g in ('btc_down', 'btc_flat', 'btc_up')}
    return out


def _stats(rows):
    n = len(rows)
    return {'n': n, 'win_rate': _mean([1.0 if r['ret_12h'] > WIN else 0.0 for r in rows]),
            'avg_4h': _mean([r['ret_4h'] for r in rows]), 'avg_12h': _mean([r['ret_12h'] for r in rows]),
            'avg_mae': _mean([r['mae'] for r in rows]), 'avg_mfe': _mean([r['mfe'] for r in rows]),
            'target_first': _mean([1.0 if r['first'] == 'target' else 0.0 for r in rows]),
            'stop_first': _mean([1.0 if r['first'] == 'stop' else 0.0 for r in rows])}


def narrative(summary):
    lines = []
    for s, st in summary.items():
        if not st['n']:
            lines.append('%s: no cases yet.' % setups.WORDS[s][0].upper() + setups.WORDS[s][1:])
            continue
        lines.append('%s: %d cases, %.0f%% up after 12 hours (average %+.2f%%), target before stop %.0f%%, worst '
                     'move %.2f%% on average.' % (setups.WORDS[s][0].upper() + setups.WORDS[s][1:], st['n'], 100 * st['win_rate'],
                                                   100 * st['avg_12h'], 100 * st['target_first'], 100 * st['avg_mae']))
    return lines
