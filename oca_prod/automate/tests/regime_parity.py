#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
regime_parity.py: cpp/bin/oca_regime refresh --replay against oca_public's oca_market.regime.refresh on the same
recorded inputs, run after run on their own data roots (OUT/py, OUT/cpp): regime.json and regime_history.jsonl byte for
byte. Runs: the recorded now, 5 minutes later (Fear & Greed and dominance carried over), 2 hours later (fetched again),
then with configs (override bear, other thresholds, a bad file = the defaults) and a short history (no SMA 200);
v2 (11/24): winter configs, override winter, a bad next_halving, and a synthetic rally-then-crash (winter, sticky bear).

  regime_parity.py --public <oca_public python/ folder> --dir OUT [--record]

--record saves live inputs once under OUT/market: btc_daily.jsonl (CANDLE rows), futures.jsonl (FUTURE rows),
slow.json (Fear & Greed + BTC dominance). Writes only under OUT. Exit 0 = equal.
"""

import argparse
import datetime
import filecmp
import json
import os
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--record', action='store_true')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_regime'))
a = ap.parse_args()
for k in ('OCAvar', 'OCAetc', 'OCA_CORE', 'OCA_CORE_MAIN_DATA'):
    os.environ.pop(k, None)
sys.path.insert(0, a.public)
from oca_market import regime as R  # noqa: E402
from oca_apis.providers import registry  # noqa: E402

UTC = datetime.timezone.utc
M = os.path.join(a.dir, 'market')
if a.record:
    shutil.rmtree(M, ignore_errors=True)
    os.makedirs(M)
    now = datetime.datetime.now(UTC).replace(microsecond=0)
    md = registry.MarketData()
    rows = md.candles('BTC-USD', 'ONE_DAY', now - datetime.timedelta(days=1460 + 210), now)
    with open(os.path.join(M, 'btc_daily.jsonl'), 'w') as f:
        for r in rows:
            f.write(json.dumps(r) + '\n')
    with open(os.path.join(M, 'futures.jsonl'), 'w') as f:
        for r in registry.futures_facts():
            f.write(json.dumps(r) + '\n')
    json.dump(R._slow(), open(os.path.join(M, 'slow.json'), 'w'))
    json.dump({'now': int(now.timestamp())}, open(os.path.join(M, 'now.json'), 'w'))
rows = [json.loads(x) for x in open(os.path.join(M, 'btc_daily.jsonl')) if x.strip()]
futures = [json.loads(x) for x in open(os.path.join(M, 'futures.jsonl')) if x.strip()]
slow_vals = json.load(open(os.path.join(M, 'slow.json')))
base = json.load(open(os.path.join(M, 'now.json')))['now']
registry.futures_facts = lambda: futures


class Market:
    def __init__(self, rows):
        self.rows = rows

    def candles(self, pid, g, s, e, order=None):
        return self.rows


def run_case(name, offsets, config=None, keep_days=None, given=None):
    global bad, same
    case_rows = given if given is not None else (rows[-keep_days:] if keep_days else rows)
    mdir = os.path.join(a.dir, 'case_' + name)
    shutil.rmtree(mdir, ignore_errors=True)
    os.makedirs(mdir)
    with open(os.path.join(mdir, 'btc_daily.jsonl'), 'w') as f:
        for r in case_rows:
            f.write(json.dumps(r) + '\n')
    shutil.copy(os.path.join(M, 'futures.jsonl'), mdir)
    shutil.copy(os.path.join(M, 'slow.json'), mdir)
    roots = {s: os.path.join(a.dir, name, s) for s in ('py', 'cpp')}
    for r in roots.values():
        shutil.rmtree(r, ignore_errors=True)
        os.makedirs(os.path.join(r, 'etc'))
        if config is not None:
            open(os.path.join(r, 'etc', 'oca_regime.json'), 'w').write(config)
    for off in offsets:
        ts = base + off
        now = datetime.datetime.fromtimestamp(ts, UTC)
        os.environ['OCA_DATA'] = roots['py']
        R.refresh(Market(case_rows), {'OCA_DATA': roots['py']}, now, lambda: dict(slow_vals))
        env = dict(os.environ, OCA_DATA=roots['cpp'])
        got = subprocess.run([a.bin, 'refresh', '--replay', mdir, '--now', str(ts)], capture_output=True, text=True, env=env)
        if got.returncode:
            print('  %s: c++ failed: %s' % (name, got.stderr.strip()))
            bad += 1
            return
        for f in ('regime.json', 'regime_history.jsonl'):
            pa, pb = (os.path.join(roots[s], 'var', 'oca_market', f) for s in ('py', 'cpp'))
            if filecmp.cmp(pa, pb, shallow=False):
                same += 1
                continue
            bad += 1
            la, lb = open(pa).read().splitlines(), open(pb).read().splitlines()
            for k in range(max(len(la), len(lb))):
                x, y = (la[k] if k < len(la) else '<none>'), (lb[k] if k < len(lb) else '<none>')
                if x != y:
                    print('  %s +%ds %s line %d\n    python: %s\n    c++:    %s' % (name, off, f, k + 1, x[:300], y[:300]))
                    break
    print('%s: %s' % (name, 'equal' if not bad else 'see above'))


bad = same = 0
run_case('default', [0, 300, 7200, 86400 + 60])
run_case('override_bear', [0], json.dumps({'override': 'bear', 'correction_drawdown_pct': 10, 'bear_drawdown_pct': 25.5}))
run_case('thresholds', [0, 600], json.dumps({'correction_drawdown_pct': 5, 'bear_drawdown_pct': 12, 'high_days': 90}))
run_case('bad_config', [0], json.dumps({'high_days': 5}))
run_case('not_json', [0], '{oops')
run_case('short_history', [0, 3600], None, keep_days=120)
run_case('winter_config', [0, 7200], json.dumps({'winter_drawdown_pct': 30, 'winter_bear_days': 10, 'cycle_days': 400,
                                                 'next_halving': '2028-05-01'}))
run_case('override_winter', [0], json.dumps({'override': 'winter'}))
run_case('bad_halving', [0], json.dumps({'next_halving': '2028-13-01'}))


def synthetic(days=1500):
    d0 = datetime.date.fromtimestamp(base) - datetime.timedelta(days=days - 1)
    out = []
    for i in range(days):
        c = 20000.0 + i * 80.25 if i < 1000 else (100250.0 * (1 - min(0.6, (i - 1000) * 0.0021)) + (i % 7) * 13.5)
        d = d0 + datetime.timedelta(days=i)
        out.append({'product_id': 'BTC-USD', 'start': d.isoformat() + 'T00:00:00Z', 'open': c, 'high': c, 'low': c,
                    'close': c, 'volume': 1.0})
    return out


for k in (1100, 1180, 1250, 1300, 1500):
    run_case('synthetic_%d' % k, [0], None, given=synthetic(k))
print('regime parity: %d file checks equal, %d differ' % (same, bad))
sys.exit(1 if bad else 0)
