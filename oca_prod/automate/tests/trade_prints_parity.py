#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
trade_prints_parity.py: cpp/bin/trade_prints_test (cpp/oca_market_db/trade_prints.h) against oca_public's
oca_market.trade_prints.summary on the same trades: made-up edge cases and, with --record, the last 100 public trades
of a few Coinbase coins saved under OUT (market data only, no keys). The summary lines must be equal.

  trade_prints_parity.py --public <oca_public python/ folder> --dir OUT [--record]

Writes only under OUT. Exit 0 = equal.
"""

import argparse
import glob
import json
import os
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--record', action='store_true')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/trade_prints_test'))
a = ap.parse_args()
sys.path.insert(0, a.public)
from oca_market import trade_prints as T  # noqa: E402

os.makedirs(a.dir, exist_ok=True)
cases = {
    'empty': [],
    'junk': [{'price': 'x', 'size': '1'}, {'price': '1', 'size': '0'}, 'no', {'price': 2, 'size': 3, 'side': 'BUY'}],
    'even': [{'trade_id': str(i), 'price': '10.5', 'size': ['0.1', '0.1', '0.25', '3'][i % 4], 'side': 'BUY' if i % 3 else 'SELL',
              'time': '2026-11-24T16:%02d:%02d.123456Z' % (i // 60, i % 60)} for i in range(40)],
    'bad_time': [{'price': '100', 'size': '0.4', 'side': 'SELL', 'time': 'yesterday'}],
}
for name, rows in cases.items():
    json.dump(rows, open(os.path.join(a.dir, 'case_%s.json' % name), 'w'))
if a.record:
    from oca_apis.providers.coinbase import Coinbase
    cb = Coinbase()
    for pid in ('BTC-USD', 'ETH-USD', 'SOL-USD', 'DOGE-USD', 'PEPE-USD'):
        json.dump(cb.trades(pid, 100), open(os.path.join(a.dir, 'live_%s.json' % pid), 'w'))
bad = n = 0
for f in sorted(glob.glob(os.path.join(a.dir, '*.json'))):
    pid = os.path.basename(f)[5:-5] if os.path.basename(f).startswith('live_') else 'TEST-USD'
    stamp = '2026-11-24T16:30:00Z'
    want = json.dumps(T.summary(pid, json.load(open(f)), stamp))
    got = subprocess.run([a.bin, f, pid, stamp], capture_output=True, text=True)
    n += 1
    if got.returncode or got.stdout.strip() != want:
        bad += 1
        print('  %s\n    python: %s\n    c++:    %s %s' % (os.path.basename(f), want, got.stdout.strip(), got.stderr[:200]))
    else:
        print('%s: equal  %s' % (os.path.basename(f), want[:160]))
print('trade prints parity: %d files, %d differ' % (n, bad))
sys.exit(1 if bad else 0)
