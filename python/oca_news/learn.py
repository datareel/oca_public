# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
News learning: for every coin that moved a lot over 24 hours (a runner up or a dump down, from a Coinbase snapshot),
what the news said about it in the 24 hours before: how many headlines, their tones and tags. Over time this shows
whether a setup like "a listing headline, then a runner" repeats. It measures past cases; it does not predict.
A case is one coin per OCA day (the first snapshot that saw the move).
"""

from __future__ import annotations

import datetime
import json
import os

from oca_common import clock, paths

from . import store

MOVE = 15.0          # % over 24 hours


def cases(products, now=None, env=None, move=MOVE):
    now = now or datetime.datetime.now(datetime.timezone.utc)
    news = store.recent(now, 24, env)
    out = []
    for p in products or []:
        ch = p.get('change_24h_pct')
        if ch is None or ch != ch or abs(ch) < move:
            continue
        pid = p['product_id']
        before = [r for r in news if pid in (r.get('products') or [])]
        out.append({'product_id': pid, 'day': clock.oca_day(now).isoformat(), 'move_pct': round(ch, 2),
                    'direction': 'runner' if ch > 0 else 'dump', 'items_before': len(before),
                    'tones': [r['tone'] for r in before], 'tags': sorted({t for r in before for t in r['tags']}),
                    'titles': [r['title'] for r in before][-5:],
                    'first_item_time': before[0]['time'] if before else ''})
    return out


def save(found, now=None, env=None):
    """Append the new cases (one per coin per day) to $OCA_DATA/var/oca_news/learn/<day>.jsonl."""
    now = now or datetime.datetime.now(datetime.timezone.utc)
    day = clock.oca_day(now)
    path = os.path.join(store.own_folder(env), 'learn', '%s.jsonl' % day.isoformat())
    have = set()
    if os.path.exists(path):
        with open(path) as f:
            have = {json.loads(line)['product_id'] for line in f if line.strip()}
    new = [c for c in found if c['product_id'] not in have]
    if new:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'a') as f:
            for c in new:
                f.write(json.dumps(c) + '\n')
    return path, new


def summary(env=None, days=30):
    """How often the runners and dumps had news before them, by tag."""
    root = os.path.join(store.own_folder(env), 'learn')
    rows = []
    if os.path.isdir(root):
        for name in sorted(os.listdir(root))[-days:]:
            with open(os.path.join(root, name)) as f:
                rows += [json.loads(line) for line in f if line.strip()]
    out = {'cases': len(rows), 'with_news': sum(1 for r in rows if r['items_before']), 'by_tag': {}}
    for r in rows:
        for t in r['tags'] or ['no_news']:
            d = out['by_tag'].setdefault(t, {'runner': 0, 'dump': 0})
            d[r['direction']] += 1
    return out
