# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
A CIP fit applied to one pick (a day trade list row): the corrected score and levels, and why. Bounded by the fit's
caps. Used by dev cores and the backtest; a production list carries corrections only when the owner turns them on.
"""

from __future__ import annotations

from .cip_model import CAPS, FEATURES
from .store import clamp, num


def score_adjustment(fit: dict, features: dict) -> tuple[float, list[str]]:
    lst = fit.get('list') or {}
    adj, why = lst.get('score_offset') or 0.0, []
    if adj:
        why.append('list bias %+.1f' % adj)
    if lst.get('features_active'):
        total = 0.0
        for name, read in FEATURES:
            f = (lst.get('features') or {}).get(name)
            v = read(features)
            if not f or v is None or not f.get('sd'):
                continue
            pts = clamp((v - f['mean']) / f['sd'], -2.0, 2.0) * f['points_per_sd']
            total += pts
            if abs(pts) >= 0.5:
                why.append('%s %+.1f' % (name, pts))
        adj += clamp(total, -CAPS['feature_total'], CAPS['feature_total'])
    adj = clamp(adj, -CAPS['total'], CAPS['total_up'])
    return round(adj, 2), why


def apply_row(fit: dict, row: dict) -> dict:
    """The row with Regression_Adj, a corrected Day_Trade_Score and the level factors applied around Buy_Start."""
    out = dict(row)
    adj, why = score_adjustment(fit, row)
    score = num(row.get('Day_Trade_Score'))
    out['Regression_Adj'] = adj
    out['Regression_Why'] = '; '.join(why)
    if score is not None:
        out['Day_Trade_Score'] = round(score + adj, 1)
    lst = fit.get('list') or {}
    ref, buy = num(row.get('Reference_Price')), num(row.get('Buy_Start'))
    if ref is not None and buy is not None:
        dip = lst.get('dip_factor', 1.0)
        out['Buy_Start'] = ref - (ref - buy) * dip
        for k in ('Sell_Target_1', 'Sell_Target_2', 'Sell_Target_3', 'Sell_Target_4'):
            t = num(row.get(k))
            if t is not None:
                out[k] = out['Buy_Start'] + (t - buy) * lst.get('target_factor', 1.0)
        stop = num(row.get('Stop_Exit'))
        if stop is not None:
            out['Stop_Exit'] = out['Buy_Start'] - (buy - stop) * lst.get('stop_factor', 1.0)
    return out
