#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
cip_parity.py: oca_prod's C++ CIP against oca_public's oca_cip on the same candles, byte for byte.

  cip_parity.py --public <oca_public python/ folder> --candles DIR [--what indicators,daily]

DIR holds CANDLE JSONL files (one coin each, e.g. oca_fetch candles --days 30 > DIR/BTC-USD.jsonl). For every file
the Python result (repr of each value) is compared with cpp/bin/oca_cip_parity's. Exit 0 = byte-equal.
"""

import argparse
import glob
import json
import os
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--candles', required=True)
ap.add_argument('--what', default='indicators,daily,peak')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_cip_parity'))
a = ap.parse_args()
sys.path.insert(0, a.public)
import pandas as pd  # noqa: E402
from oca_cip.indicators import calculate_indicators  # noqa: E402
from oca_cip.marketdata import daily_bars, to_ohlcv  # noqa: E402
from oca_market import peak_hours  # noqa: E402

COLS = ['SMA_50', 'SMA_200', 'EMA_9', 'EMA_20', 'VWAP', 'PSAR', 'SAR_Trend', 'MACD', 'MACD_Signal', 'MACD_Hist',
        'RSI_14', 'ADX_14', 'Plus_DI', 'Minus_DI', 'ATR_14']


def r(v):
    return json.dumps(float(v), allow_nan=True)


def python(what, path):
    rows = [json.loads(line) for line in open(path) if line.strip()]
    candles = pd.DataFrame(rows)
    h = to_ohlcv(candles)
    out = []
    if what == 'indicators':
        d = calculate_indicators(h, intraday=True)
        for t, row in d.iterrows():
            out.append(' '.join([str(int(t.timestamp()))] + [r(row[c]) for c in COLS]))
    elif what == 'peak':
        candles2 = h.reset_index().rename(columns={'Time': 'start', 'Open': 'open', 'High': 'high', 'Low': 'low',
                                                   'Close': 'close', 'Volume': 'volume'})
        prof = peak_hours.build_profile(candles2)
        for _, row in prof.iterrows():
            out.append(' '.join([str(int(row['how'])), str(int(row['n']))] + [r(row[c]) for c in
                       ('quote_volume', 'range_pct', 'ret_pct', 'up_frac', 'vol_index', 'range_index', 'activity')]))
        for _, w in peak_hours.peak_windows(prof, threshold=1.2).iterrows():
            out.append('W %d %d %d %s|%s %s %s %s' % (w['start_how'], w['end_how'], w['hours'], w['start'], w['end'],
                                                      r(w['activity']), r(w['ret_pct']), r(w['up_frac'])))
    else:
        d = daily_bars(h)
        for t, row in d.iterrows():
            out.append(' '.join([t.strftime('%Y-%m-%d'), r(row['Open']), r(row['High']), r(row['Low']), r(row['Close']),
                                 r(row['Volume']), str(int(row['Bars']))]))
    return '\n'.join(out) + '\n'


bad = 0
files = sorted(glob.glob(os.path.join(a.candles, '*.jsonl')))
for what in a.what.split(','):
    values = 0
    for path in files:
        want = python(what, path)
        got = subprocess.run([a.bin, what, path], capture_output=True, text=True).stdout
        values += sum(len(l.split()) - 1 for l in want.splitlines())  # noqa: E741
        if got != want:
            bad += 1
            for i, (x, y) in enumerate(zip(got.splitlines(), want.splitlines())):
                if x != y:
                    xs, ys = x.split(), y.split()
                    diff = [(k, xs[k], ys[k]) for k in range(min(len(xs), len(ys))) if xs[k] != ys[k]]
                    print('%s %s line %d: first differences (column, c++, python): %s' % (what, os.path.basename(path), i + 1, diff[:4]))
                    break
            else:
                print('%s %s: line counts differ' % (what, os.path.basename(path)))
    print('%s: %d files, %d values%s' % (what, len(files), values, '' if not bad else ' (differences above)'))
sys.exit(1 if bad else 0)
