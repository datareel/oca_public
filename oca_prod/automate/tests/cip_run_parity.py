#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
cip_run_parity.py: a whole CIP run, oca_prod's C++ (cpp/bin/oca_cip_run --replay) against oca_public's oca_cip
pipeline, on the same recorded market, file by file and byte for byte.

  cip_run_parity.py --public <oca_public python/ folder> --dir DIR [--record]

--record runs the Python pipeline once on the live market (public data, no keys) and saves what it was given
under DIR/market (products.jsonl, candles/<P>.jsonl, books/<P>.json, fear_greed.json, now.txt). Then both sides
run on DIR/market at the same time: the Python into DIR/py, the C++ into DIR/cpp, and every data file is compared
(the CSV files, cip_market.json, the archive copies, the watch list). Writes only under DIR. Exit 0 = equal.
"""

import argparse
import datetime
import filecmp
import json
import os
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--record', action='store_true')
ap.add_argument('--no-pages', action='store_true', help='leave out the .html / .css files')
ap.add_argument('--public-pages', action='store_true', help='also the public copies (OCA_PUBLIC_FRAGMENTS on)')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_cip_run'))
a = ap.parse_args()
os.environ['OCA_PUBLIC_FRAGMENTS'] = 'on' if a.public_pages else 'off'
os.environ['OCA_DATA'] = os.path.join(a.dir, 'oca_data')       # the bar cache of the recording run
sys.path.insert(0, a.public)
import pandas as pd  # noqa: E402
from oca_cip import pipeline  # noqa: E402
from oca_cip.config import Paths, Settings  # noqa: E402
from oca_cip.marketdata import Provider  # noqa: E402
from oca_cip import market as cip_market  # noqa: E402

UTC = datetime.timezone.utc
M = os.path.join(a.dir, 'market')


def dump(path, rows):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        for r in rows:
            f.write(json.dumps(r, allow_nan=True) + '\n')


def read(path):
    return [json.loads(x) for x in open(path) if x.strip()]


class Registry:
    """products / book from the recording (replay), or the live registry with every answer saved (record)."""
    def __init__(self, live=None):
        self.live = live
        self.saved_products = []

    def products(self, quote='USD', order=None):
        if self.live:
            rows = self.live.products(quote, order=order)
            self.saved_products.extend(rows)
            dump(os.path.join(M, 'products.jsonl'), self.saved_products)
            return rows
        return read(os.path.join(M, 'products.jsonl'))

    def book(self, product_id, limit=250, order=None):
        if self.live:
            b = self.live.book(product_id, limit, order=order)
            dump(os.path.join(M, 'books', product_id + '.json'), [b])
            return b
        p = os.path.join(M, 'books', product_id + '.json')
        if not os.path.exists(p):
            raise RuntimeError('no recorded book')
        return read(p)[0]


class Store:
    def __init__(self, live=None):
        self.live = live

    def save_products(self, rows):
        return None

    def candles(self, product_id, granularity, start, end):
        p = os.path.join(M, 'candles', product_id + '.jsonl')
        if self.live:
            rows = self.live.candles(product_id, granularity, start, end)
            dump(p, rows)
            return rows
        if not os.path.exists(p):
            raise RuntimeError('%s candles: every source failed' % product_id)
        return read(p)


def python_run(out_root, now, live=False):
    if live:
        from oca_apis.providers import registry
        from oca_market import bars
        reg = registry.MarketData()
        md = cip_market.MarketData(market=Registry(reg), store=Store(bars.BarStore(reg, now=lambda: now)), now=lambda: now)
    else:
        md = cip_market.MarketData(market=Registry(), store=Store(), now=lambda: now)
    prov = Provider(market=md)

    def fear_greed():
        p = os.path.join(M, 'fear_greed.json')
        if live:
            try:
                from oca_market import sentiment
                df = sentiment.fear_greed(days=1)
                v = None if df.empty else {k: (x.item() if hasattr(x, 'item') else x) for k, x in df.iloc[0].to_dict().items()}
            except Exception:  # noqa: BLE001
                v = None
            open(p, 'w').write(json.dumps(v) + '\n')
            return v
        v = json.loads(open(p).read()) if os.path.exists(p) else None
        return v
    prov.fear_greed = fear_greed
    paths = Paths(root=__import__('pathlib').Path(out_root))
    return pipeline.run([], Settings(), paths, prov, now=pd.Timestamp(now))


if a.record:
    now = datetime.datetime.now(UTC).replace(microsecond=0)
    os.makedirs(M, exist_ok=True)
    open(os.path.join(M, 'now.txt'), 'w').write(str(int(now.timestamp())) + '\n')
    python_run(os.path.join(a.dir, 'record_run'), now, live=True)
now_s = int(open(os.path.join(M, 'now.txt')).read())
now = datetime.datetime.fromtimestamp(now_s, UTC)
py_root, cpp_root = os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp')
for d in (py_root, cpp_root):
    subprocess.run(['rm', '-rf', d])
python_run(py_root, now)
got = subprocess.run([a.bin, '--replay', M, '--now', str(now_s), '--out', os.path.join(cpp_root, 'screeners', 'cip')],
                     capture_output=True, text=True)
print(got.stdout.strip())
if got.returncode:
    print(got.stderr[-2000:])
pyc, cc = os.path.join(py_root, 'screeners', 'cip'), os.path.join(cpp_root, 'screeners', 'cip')
bad = same = 0
for base, _, files in os.walk(pyc):
    for f in sorted(files):
        if a.no_pages and (f.endswith('.html') or f.endswith('.css')):
            continue
        rel = os.path.relpath(os.path.join(base, f), pyc)
        other = os.path.join(cc, rel)
        if not os.path.exists(other):
            print('missing in C++:', rel)
            bad += 1
        elif not filecmp.cmp(os.path.join(base, f), other, shallow=False):
            print('differs:', rel)
            a_lines, b_lines = open(os.path.join(base, f)).read().splitlines(), open(other).read().splitlines()
            for i, (x, y) in enumerate(zip(a_lines, b_lines)):
                if x != y:
                    xs, ys = x.split(','), y.split(',')
                    hdr = a_lines[0].split(',') if rel.endswith('.csv') else []
                    d = [(hdr[k] if k < len(hdr) else k, xs[k], ys[k]) for k in range(min(len(xs), len(ys))) if xs[k] != ys[k]]
                    if rel.endswith('.html'):
                        k = next(j for j in range(min(len(x), len(y)) + 1) if j >= min(len(x), len(y)) or x[j] != y[j])
                        print('   line %d at char %d\n     python: ...%s\n     c++:    ...%s' % (i + 1, k, x[max(0, k - 120):k + 120], y[max(0, k - 120):k + 120]))
                        break
                    print('   line %d (column, python, c++): %s' % (i + 1, d[:5] if d else (x[:300], y[:300])))
                    break
            else:
                print('   line counts: python %d, c++ %d' % (len(a_lines), len(b_lines)))
            bad += 1
        else:
            same += 1
print('cip run parity: %d files byte-equal, %d differ or missing' % (same, bad))
sys.exit(1 if bad else 0)
