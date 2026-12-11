#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
patterns_parity.py: oca_prod's C++ pattern study (cpp/bin/oca_patterns study --replay) against oca_public's
oca_patterns study and oca_db patterns feed on the same synthetic hourly bars (random walks with planted flushes,
VWAP holds and breakouts on volume, across the DST change; a stablecoin and a disabled coin in the snapshot):
detections.jsonl, study.json, the printed summary and the Patterns DB feed files byte for byte.

  patterns_parity.py --public <oca_public python/ folder> --dir SCRATCH [--coins 8] [--days 30] [--seed 3]

Writes only under SCRATCH. Exit 0 = equal.
"""

import argparse
import contextlib
import datetime
import io
import json
import math
import os
import random
import re
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--coins', type=int, default=8)
ap.add_argument('--days', type=int, default=30)
ap.add_argument('--seed', type=int, default=3)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_patterns'))
a = ap.parse_args()
sys.path.insert(0, a.public)
import pandas as pd  # noqa: E402
from oca_cip.marketdata import to_ohlcv  # noqa: E402
from oca_patterns import study  # noqa: E402
from oca_db import jsonl  # noqa: E402
from oca_db.feeds import patterns as pfeed  # noqa: E402

UTC = datetime.timezone.utc
rng = random.Random(a.seed)
shutil.rmtree(a.dir, ignore_errors=True)
R, PY, CP = os.path.join(a.dir, 'replay'), os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp')
for d in (R, PY, CP):
    os.makedirs(d)
END = datetime.datetime(2026, 11, 10, 14, 0, tzinfo=UTC)
START = END - datetime.timedelta(days=a.days + 3)
pids = ['USDC-USD', 'BTC-USD'] + ['P%d-USD' % i for i in range(a.coins)] + ['OFF-USD']
prods = [{'product_id': p, 'trading_disabled': p == 'OFF-USD', 'quote_volume_24h': 1e6} for p in pids]
open(os.path.join(R, 'products.jsonl'), 'w').write(''.join(json.dumps(r) + '\n' for r in prods))
for p in pids:
    price, t, rows = rng.choice([0.5, 3.0, 40.0, 900.0]) * (100 if p == 'BTC-USD' else 1), START, []
    vol = 0.01 if p != 'BTC-USD' else 0.004
    k = 0
    while t < END:
        o = price
        shock = 0.0
        r = rng.random()
        if r < 0.02:
            shock = -6 * vol                                   # a flush bar
        elif r < 0.03:
            shock = 5 * vol                                     # a breakout bar
        price *= math.exp(rng.gauss(0, vol) + shock)
        if r < 0.02:
            price = o * math.exp(-1 * vol)                      # it closes off the low
        lo = min(o, price) * math.exp(-abs(rng.gauss(0, vol / 2)) + (shock if r < 0.02 else 0))
        hi = max(o, price) * math.exp(abs(rng.gauss(0, vol / 2)))
        v = rng.uniform(100, 1000) * (4 if 0.02 <= r < 0.03 else 1)
        rows.append({'product_id': p, 'start': t.strftime('%Y-%m-%dT%H:%M:%SZ'), 'open': o, 'high': hi, 'low': lo, 'close': price,
                     'volume': round(v, 4), 'source': 'coinbase'})
        if k % 211 == 17:   # a duplicated bar (the last one counts)
            rows.append(dict(rows[-1], close=price * 1.001))
        t += datetime.timedelta(hours=1)
        k += 1
    if p != 'P3-USD':
        open(os.path.join(R, p + '.jsonl'), 'w').write(''.join(json.dumps(x) + '\n' for x in rows))

# the Python side, as oca_patterns cli.main with the recorded bars
now = END
start = now - datetime.timedelta(days=a.days)
from oca_apis import records  # noqa: E402
sel = [r for r in prods if not records.is_stablecoin(r['product_id']) and not r.get('trading_disabled')][:40]
frames = {}
for r in sel + [{'product_id': 'BTC-USD'}]:
    path = os.path.join(R, r['product_id'] + '.jsonl')
    if not os.path.exists(path):
        continue
    rows = [json.loads(x) for x in open(path)]
    rows = [x for x in rows if start <= datetime.datetime.strptime(x['start'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=UTC) < now]
    df = pd.DataFrame(rows)
    frames[r['product_id']] = to_ohlcv(df)
rows = study.collect(frames, frames.get('BTC-USD'))
summary = study.summarize(rows)
out = os.path.join(PY, 'var', 'oca_patterns')
os.makedirs(out)
with open(os.path.join(out, 'detections.jsonl'), 'w') as f:
    for r in rows:
        f.write(json.dumps(r) + '\n')
with open(os.path.join(out, 'study.json'), 'w') as f:
    json.dump({'generated': now.isoformat(timespec='seconds'), 'coins': len(frames), 'days': a.days, 'summary': summary}, f, indent=1)
py_lines = '\n'.join(study.narrative(summary)) + '\n'
os.environ.update(OCA_DATA=PY, OCAdata=PY, OCA_NODE='testnode')
for k in ('OCAvar',):
    os.environ.pop(k, None)
for day, objs in pfeed.objects(rows, node='testnode').items():
    jsonl.append('patterns', day, objs)
got = subprocess.run([a.bin, 'study', '--replay', R, '--now', str(int(now.timestamp())), '--days', str(a.days)], capture_output=True, text=True,
                     env=dict(os.environ, OCA_DATA=CP, OCAdata=CP))
bad = 0


def same(what, x, y):
    global bad
    if x == y:
        print('%s: equal (%d bytes)' % (what, len(x)))
        return
    bad += 1
    xl, yl = x.splitlines(), y.splitlines()
    for k in range(max(len(xl), len(yl))):
        p = xl[k] if k < len(xl) else '<none>'
        q = yl[k] if k < len(yl) else '<none>'
        if p != q:
            print('%s differs at line %d\n  python: %s\n  c++:    %s' % (what, k + 1, p[:400], q[:400]))
            return


same('summary lines', py_lines, got.stdout)
for name in ('detections.jsonl', 'study.json'):
    same(name, open(os.path.join(out, name)).read(), open(os.path.join(CP, 'var', 'oca_patterns', name)).read())
fd = os.path.join('var', 'oca_db', 'patterns')
TIME = re.compile(r'"time_us": \d+')
for name in sorted(set(os.listdir(os.path.join(PY, fd))) | set(os.listdir(os.path.join(CP, fd)))):
    x = os.path.join(PY, fd, name)
    y = os.path.join(CP, fd, name)
    same('feed ' + name, open(x).read() if os.path.exists(x) else '<missing>', open(y).read() if os.path.exists(y) else '<missing>')
print('%d detections; %s' % (len(rows), {s: v['n'] for s, v in summary.items()}))
print('patterns parity: %d differ' % bad)
sys.exit(1 if bad else 0)
