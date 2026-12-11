# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Nearest past picks: the validation learning records (screeners/cip/validation/learning.jsonl) are the corpus; a pick's
vector is its standardized features; distance is Euclidean over the features both have. The answer: the k nearest,
their outcomes, and a plain summary ("of the 10 most similar past picks, 4 won, average -0.8%").
"""

from __future__ import annotations

import json
import math
from pathlib import Path

FEATURES = ('RVOL', 'Change_4h', 'Change_24h', 'ATR_Pct', 'RSI_14', 'Spread_Pct', 'Runup_P70', 'Reward_Risk',
            'In_Peak', 'Weekend')
WIN = 0.002


def _f(x):
    try:
        v = float(x)
    except (TypeError, ValueError):
        return None
    return None if v != v else v


def vector(features: dict) -> dict:
    out = {}
    for k in FEATURES:
        if k == 'In_Peak':
            v = 1.0 if features.get('Peak_State') == 'in' else 0.0 if features.get('Peak_State') else None
        elif k == 'Weekend':
            w = features.get('Weekend')
            v = None if w is None else 1.0 if w in (True, 'True', 'true', 1) else 0.0
        elif k == 'RVOL':
            r = _f(features.get('RVOL'))
            v = math.log1p(max(r, 0.0)) if r is not None else None
        else:
            v = _f(features.get(k))
        if v is not None:
            out[k] = v
    return out


def load_corpus(data_dir) -> list[dict]:
    path = Path(data_dir) / 'screeners' / 'cip' / 'validation' / 'learning.jsonl'
    if not path.exists():
        return []
    rows = [json.loads(line) for line in path.read_text().splitlines() if line.strip()]
    return [r for r in rows if r.get('entered') and _f(r.get('net_pct')) is not None]


def scales(corpus):
    vals = {}
    for r in corpus:
        for k, v in vector(r.get('features') or {}).items():
            vals.setdefault(k, []).append(v)
    out = {}
    for k, vs in vals.items():
        mu = sum(vs) / len(vs)
        sd = math.sqrt(sum((v - mu) ** 2 for v in vs) / len(vs))
        if sd > 1e-12:
            out[k] = (mu, sd)
    return out


def nearest(features: dict, corpus, k=10, sc=None, exclude=None):
    sc = sc or scales(corpus)
    q = vector(features)
    scored = []
    for r in corpus:
        if exclude and (r.get('trading_day'), r.get('product')) == exclude:
            continue
        v = vector(r.get('features') or {})
        common = [f for f in sc if f in q and f in v]
        if len(common) < 4:
            continue
        d = math.sqrt(sum(((q[f] - v[f]) / sc[f][1]) ** 2 for f in common) / len(common))
        scored.append((d, r))
    scored.sort(key=lambda x: x[0])
    near = scored[:k]
    nets = [_f(r['net_pct']) for _, r in near]
    wins = sum(1 for n in nets if n > WIN)
    return {'n': len(near), 'wins': wins, 'avg_net_pct': sum(nets) / len(nets) if nets else None,
            'cases': [{'day': r['trading_day'], 'product': r['product'], 'distance': round(d, 3),
                       'net_pct': _f(r['net_pct']), 'outcome': r.get('outcome')} for d, r in near],
            'summary': ('of the %d most similar past picks, %d won, average %+.1f%%' % (
                len(near), wins, 100 * sum(nets) / len(nets))) if nets else 'no similar past picks yet'}


def backtest(corpus, k=10):
    """Leave one out: does the analogs' average sort the picks? Spearman of the analog average vs the real result."""
    from oca_regression.backtest import spearman
    sc = scales(corpus)
    pred, real = [], []
    for r in corpus:
        res = nearest(r.get('features') or {}, [c for c in corpus if c['trading_day'] < r['trading_day']], k, sc)
        if res['n'] >= 5:
            pred.append(res['avg_net_pct'])
            real.append(_f(r['net_pct']))
    return {'tested': len(pred), 'spearman': spearman(pred, real)}
