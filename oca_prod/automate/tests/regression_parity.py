#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
regression_parity.py: oca_prod's C++ CIP regression (cpp/bin/oca_regression) against oca_public's oca_regression on
the same made-up validation records (picks whose relative volume and collapse risk move the results, missing and
odd feature values, block trades): corrections.json and its history copy byte for byte (the host name fixed), the
fit's printed findings and the walk-forward backtest table.

  regression_parity.py --public <oca_public python/ folder> --dir SCRATCH [--days 40] [--per-day 8] [--seed 1]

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
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--days', type=int, default=40)
ap.add_argument('--per-day', type=int, default=8)
ap.add_argument('--seed', type=int, default=1)
ap.add_argument('--ledgers', nargs='*', default=[], help='folders of recorded trader ledgers for the trader fit')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_regression'))
a = ap.parse_args()
os.environ['TZ'] = 'America/New_York'
import time  # noqa: E402
time.tzset()
sys.path.insert(0, a.public)
from oca_regression import backtest, cip_model, store  # noqa: E402

store.host = lambda: 'testhost'
rng = random.Random(a.seed)
shutil.rmtree(a.dir, ignore_errors=True)
PY, CP = os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp')
picks, blocks = [], []
for d in range(a.days):
    day = (datetime.date(2026, 9, 20) + datetime.timedelta(days=d)).isoformat()
    for i in range(a.per_day):
        rvol = rng.uniform(0.5, 8)
        risk = rng.choice(['Low', 'Low', 'Medium', 'High'])
        win = rng.random() < 0.15 + 0.07 * rvol - (0.15 if risk == 'High' else 0)
        entered = rng.random() < 0.65
        feats = {'Day_Trade_Score': rng.choice([45, 52.5, '61', None]), 'RVOL': rng.choice([rvol, rvol, str(round(rvol, 3)), None, -1.0]),
                 'ATR_Pct': rng.choice([rng.uniform(0.005, 0.05), float('nan')]), 'Runup_P70': rng.uniform(0.01, 0.12),
                 'Gain_To_Peak_Pct': rng.uniform(0.02, 0.2), 'Reward_Risk': rng.uniform(1, 5), 'Change_24h': rng.uniform(-0.2, 0.4),
                 'Spread_Pct': rng.choice([rng.uniform(0.01, 0.4), None]), 'Warning_Count': rng.choice([0, 1, 2, 3]),
                 'Collapse_Risk': risk, 'Peak_State': rng.choice(['in', 'before', 'after', None]),
                 'Weekend': rng.choice([True, False, 'True', 'false', 1, 0])}
        if rng.random() < 0.2:
            feats['Regression_Adj'] = rng.choice([1.5, -2.0, '0.5'])
        rec = {'trading_day': day, 'product': 'C%d-USD' % i, 'rank': i + 1, 'features': feats,
               'entered': entered, 'net_pct': (rng.uniform(0.003, 0.05) if win else rng.uniform(-0.04, 0.0015)) if entered else None,
               'targets_hit': rng.choice([1, 2, 3]) if win and entered else 0, 'stopped': (not win) and entered and rng.random() < 0.6}
        if rng.random() < 0.85:
            rec['predicted_score'] = round(38 + 3 * rvol, 1)
        picks.append(rec)
        for b in cip_model.BLOCKS:
            if rng.random() < 0.8:
                ent = rng.random() < 0.7
                blocks.append({'trading_day': day, 'product': 'C%d-USD' % i, 'block': b, 'in_peak': rng.random() < 0.4,
                               'entered': ent, 'stopped': ent and rng.random() < 0.3,
                               'net_pct': (rng.uniform(-0.03, 0.03) + (0.006 if b == 'US' else -0.004)) if ent else None})
for root in (PY, CP):
    v = os.path.join(root, 'screeners', 'cip', 'validation')
    os.makedirs(v)
    with open(os.path.join(v, 'learning.jsonl'), 'w') as f:
        for p in picks:
            f.write(json.dumps(p) + '\n')
        f.write('not json\n')
    with open(os.path.join(v, 'learning_blocks.jsonl'), 'w') as f:
        for b in blocks:
            f.write(json.dumps(b) + '\n')
NOW = int(datetime.datetime(2026, 11, 19, 1, 0, tzinfo=datetime.timezone(datetime.timedelta(hours=-5))).timestamp())
env = dict(os.environ, OCA_DATA=CP, OCAdata=CP, OCA_REGRESSION_HOST='testhost', TZ='America/New_York')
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
            print('%s differs at line %d\n  python: %s\n  c++:    %s' % (what, k + 1, p[:300], q[:300]))
            return


now_dt = datetime.datetime.fromtimestamp(NOW).astimezone()
doc = cip_model.fit(PY, now=now_dt)
path = store.write('cip', doc, PY)
py_out = ''.join('[%s] %s: %s\n' % (f['severity'], f['area'], f['text']) for f in doc['findings']) + 'written: %s\n' % path
got = subprocess.run([a.bin, 'fit', 'cip', '--now', str(NOW)], capture_output=True, text=True, env=env)
same('fit output', py_out.replace(PY, 'ROOT'), (got.stdout + got.stderr).replace(CP, 'ROOT'))
rel = os.path.join('var', 'oca_regression', 'cip')
same('corrections.json', open(os.path.join(PY, rel, 'corrections.json')).read(), open(os.path.join(CP, rel, 'corrections.json')).read())
for name in sorted(os.listdir(os.path.join(PY, rel, 'history'))):
    q = os.path.join(CP, rel, 'history', name)
    same('history/' + name, open(os.path.join(PY, rel, 'history', name)).read(), open(q).read() if os.path.exists(q) else '<missing>')
print('features active %s, offset %s, %d findings' % (doc['list']['features_active'], doc['list']['score_offset'], len(doc['findings'])))
out = backtest.run(PY, 7)
out.pop('per_day')
got = subprocess.run([a.bin, 'backtest', '--warmup', '7'], capture_output=True, text=True, env=env)
same('backtest', json.dumps(out, indent=1) + '\n', got.stdout + got.stderr)
for hours in (2, 40):
    got = subprocess.run([a.bin, 'show', 'cip', '--now', str(NOW + hours * 3600)], capture_output=True, text=True, env=env)
    d2, why = store.read('cip', PY, now=datetime.datetime.fromtimestamp(NOW + hours * 3600).astimezone())
    exp = ''.join('[%s] %s: %s\n' % (f['severity'], f['area'], f['text']) for f in d2['findings']) if d2 else why + '\n'
    same('show after %d h' % hours, exp, got.stdout)

# ---- the trader fit on recorded ledgers (--ledgers: folders of trading/coinbase/virtual/<day>.jsonl), each as its own day ----
if a.ledgers:
    from oca_regression import trader_model  # noqa: E402
    import glob  # noqa: E402
    srcs = sorted(p for d in a.ledgers for p in glob.glob(os.path.join(d, '*.jsonl')))
    for root in (PY, CP):
        m = os.path.join(root, 'trading', 'coinbase', 'virtual')
        os.makedirs(m, exist_ok=True)
        for i, src in enumerate(srcs):
            shutil.copy(src, os.path.join(m, (datetime.date(2026, 11, 2) + datetime.timedelta(days=i)).isoformat() + '.jsonl'))
        open(os.path.join(m, 'notes.jsonl'), 'w').write('{}\n')       # not a day: left out
    doc = trader_model.fit(PY, 'virtual', now=now_dt)
    path = store.write('trader', doc, PY)
    py_out = ''.join('[%s] %s: %s\n' % (f['severity'], f['area'], f['text']) for f in doc['findings']) + 'written: %s\n' % path
    got = subprocess.run([a.bin, 'fit', 'trader', '--mode', 'virtual', '--now', str(NOW)], capture_output=True, text=True, env=env)
    same('trader fit output (%d ledgers, %d trades)' % (len(srcs), doc['inputs']['trades']), py_out.replace(PY, 'ROOT'),
         (got.stdout + got.stderr).replace(CP, 'ROOT'))
    rel = os.path.join('var', 'oca_regression', 'trader', 'corrections.json')
    same('trader corrections.json', open(os.path.join(PY, rel)).read(), open(os.path.join(CP, rel)).read())
print('regression parity: %d differ' % bad)
sys.exit(1 if bad else 0)
