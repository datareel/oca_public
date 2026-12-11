# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Walk-forward check of the CIP fit: for each validated day after the first `warmup` days, fit on the days before it
only, correct that day's scores, and compare how well the raw and the corrected scores sort the picks (Spearman rank
correlation with the net result, and the win rate of the better half). A correction earns its keep only if the
corrected scores sort better out of sample.
"""

from __future__ import annotations

import json
from pathlib import Path

from . import apply, cip_model
from .store import mean, num


def _ranks(xs):
    order = sorted(range(len(xs)), key=lambda i: xs[i])
    r = [0.0] * len(xs)
    i = 0
    while i < len(order):
        j = i
        while j + 1 < len(order) and xs[order[j + 1]] == xs[order[i]]:
            j += 1
        for k in range(i, j + 1):
            r[order[k]] = (i + j) / 2
        i = j + 1
    return r


def spearman(a, b):
    if len(a) < 3:
        return None
    ra, rb = _ranks(a), _ranks(b)
    ma, mb = mean(ra), mean(rb)
    cov = sum((x - ma) * (y - mb) for x, y in zip(ra, rb))
    va = sum((x - ma) ** 2 for x in ra) ** 0.5
    vb = sum((y - mb) ** 2 for y in rb) ** 0.5
    return cov / (va * vb) if va and vb else None


def run(data_dir, warmup=7) -> dict:
    path = Path(data_dir) / 'screeners' / 'cip' / 'validation' / 'learning.jsonl'
    rows = []
    if path.exists():
        for line in path.read_text().splitlines():
            if not line.strip():
                continue
            try:
                rows.append(json.loads(line))
            except ValueError:          # a corrupt line is skipped, as cip_model._load does (and the C++)
                continue
    days = sorted({r['trading_day'] for r in rows})
    raw, cor, net = [], [], []
    per_day = []
    for i, day in enumerate(days):
        if i < warmup:
            continue
        f = cip_model.fit(data_dir, until=days[i - 1])
        today = [r for r in rows if r['trading_day'] == day and r.get('entered') and num(r.get('net_pct')) is not None]
        for r in today:
            s = cip_model.raw_score(r)
            if s is None:
                continue
            adj, _ = apply.score_adjustment(f, r.get('features') or {})
            raw.append(s)
            cor.append(s + adj)
            net.append(num(r['net_pct']))
        per_day.append({'day': day, 'picks': len(today), 'offset': (f.get('list') or {}).get('score_offset')})

    def top_half(scores):
        if not scores:
            return None
        cut = sorted(scores)[len(scores) // 2]
        sel = [n for s, n in zip(scores, net) if s >= cut]
        return mean([1.0 if n > cip_model.WIN else 0.0 for n in sel])

    return {'days': len(days), 'tested_days': len(per_day), 'tested_picks': len(net),
            'spearman_raw': spearman(raw, net), 'spearman_corrected': spearman(cor, net),
            'top_half_win_raw': top_half(raw), 'top_half_win_corrected': top_half(cor),
            'win_rate_all': mean([1.0 if n > cip_model.WIN else 0.0 for n in net]), 'per_day': per_day}
