#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
entry_gates_parity.py: cpp/bin/entry_gates_test (the downtrend gate and the market character, cpp/oca_trader/entry_gates.h) against oca_public's
oca_trader.entry_gates.downtrend on every --window bar window of each CANDLE JSONL file given (real recorded 5 minute
bars), plus made-up rising and falling series. The flag (reason, price, vwap, ema20, sar) must be equal, None too.

  entry_gates_parity.py --public <oca_public python/ folder> FILE.jsonl ... [--window 36] [--dir OUT]
"""

import argparse
import json
import os
import subprocess
import sys
import tempfile

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--window', type=int, default=36)
ap.add_argument('--dir', default=None)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/entry_gates_test'))
ap.add_argument('files', nargs='*')
a = ap.parse_args()
sys.path.insert(0, a.public)
import pandas as pd  # noqa: E402
from oca_trader import entry_gates as G  # noqa: E402

work = a.dir or tempfile.mkdtemp()
os.makedirs(work, exist_ok=True)
files = list(a.files)
for name, step in (('rise', 0.37), ('fall', -0.41), ('flat', 0.0)):     # made-up series, with some noise
    p = os.path.join(work, 'made_%s.jsonl' % name)
    with open(p, 'w') as f:
        for i in range(80):
            c = 100 + step * i + (0.9 if i % 7 == 3 else -0.6 if i % 5 == 1 else 0.0)
            f.write(json.dumps({'product_id': 'X-USD', 'start': '2026-11-19T%02d:%02d:00Z' % (i * 5 // 60, i * 5 % 60),
                                'open': c, 'high': c + 0.3 + (i % 3) * 0.1, 'low': c - 0.25, 'close': c,
                                'volume': 10.0 + (i % 4) * 3.5}) + '\n')
    files.append(p)
bad = flagged = total = 0
chars = {}
for path in files:
    rows = [json.loads(x) for x in open(path) if x.strip()]
    df = pd.DataFrame(rows)
    df['start'] = pd.to_datetime(df['start'], utc=True)
    df = df.drop_duplicates('start', keep='last').sort_values('start')
    frame = pd.DataFrame({'Open': df['open'].astype(float).values, 'High': df['high'].astype(float).values,
                          'Low': df['low'].astype(float).values, 'Close': df['close'].astype(float).values,
                          'Volume': df['volume'].astype(float).values}, index=df['start'].values)
    got = subprocess.run([a.bin, path, str(a.window)], capture_output=True, text=True)
    if got.returncode:
        print('FAIL %s: %s' % (path, got.stderr.strip()))
        bad += 1
        continue
    for line in got.stdout.splitlines():
        rec = json.loads(line)
        end = rec['end']
        win = frame.iloc[max(0, end - a.window):end]
        py = G.downtrend(win)
        total += 1
        flagged += py is not None
        mc = G.market_character(win)
        chars[mc] = chars.get(mc, 0) + 1
        want = json.dumps([py, mc])
        have = json.dumps([rec['flag'], rec.get('character')])
        if want != have:
            bad += 1
            if bad <= 5:
                print('differs %s window ending %d\n  python: %s\n  c++:    %s' % (os.path.basename(path), end, want, have))
print('entry gates parity: %d windows (%d flagged; market character %s), %d differ' % (
    total, flagged, ', '.join('%s %d' % (k, v) for k, v in sorted(chars.items(), key=lambda kv: str(kv[0]))), bad))
sys.exit(1 if bad else 0)
