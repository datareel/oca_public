#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
validate_parity.py: oca_prod's C++ CIP validation (cpp/bin/oca_cip_validate --replay) against oca_public's
oca_cip.validate / pipeline.run_validation on the same synthetic days: archived lists (several a day around the 00:30
cutoff, plain and .gz, one for the next day after the flatten), the 24 hour block levels, 5 minute bars (some coins
hourly only, one with none), entry styles, exit modes, peak windows (wrapping, missing), size factors and warnings.
Compared byte for byte: cip_validation_<day>.csv, cip_validation_blocks_<day>.csv, learning.jsonl, learning_blocks.jsonl.

  validate_parity.py --public <oca_public python/ folder> --template <archived cip_daytrade_top10_*.csv> --dir SCRATCH
                     [--days 6] [--seed 5] [--settings]

Writes only under SCRATCH. Exit 0 = equal.
"""

import argparse
import copy
import csv
import datetime
import gzip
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
ap.add_argument('--template', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--days', type=int, default=6)
ap.add_argument('--seed', type=int, default=5)
ap.add_argument('--settings', action='store_true', help='a trade_settings.json with other fees and exit thresholds')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_cip_validate'))
a = ap.parse_args()
os.environ['OCA_PUBLIC_FRAGMENTS'] = 'on'
sys.path.insert(0, a.public)
import pandas as pd  # noqa: E402
from oca_cip import pipeline  # noqa: E402
from oca_cip.config import Paths  # noqa: E402
from oca_cip.marketdata import Provider  # noqa: E402
from oca_common import clock  # noqa: E402

UTC, ET = datetime.timezone.utc, clock.ET
rng = random.Random(a.seed)
shutil.rmtree(a.dir, ignore_errors=True)
PY, CP, BARS = os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp'), os.path.join(a.dir, 'bars')
template = list(csv.DictReader(open(a.template)))
cols = list(template[0].keys())
levels_t = os.path.join(os.path.dirname(a.template), os.path.basename(a.template).replace('cip_daytrade_top10_', 'cip_daytrade_levels_24h_'))
lv_rows = list(csv.DictReader(open(levels_t)))
lv_cols = list(lv_rows[0].keys())

first = datetime.date(2026, 10, 28)       # the days cross the 11/01 DST change
days = [first + datetime.timedelta(days=i) for i in range(a.days)]
NOW = datetime.datetime.combine(days[-1] + datetime.timedelta(days=1), datetime.time(9, 0), ET)


def fmt(v):
    return ('%.6g' % v) if isinstance(v, float) else str(v)


def write_csv(path, rows, columns, gz=False):
    buf = io.StringIO()
    w = csv.DictWriter(buf, fieldnames=columns, lineterminator='\n')
    w.writeheader()
    for r in rows:
        w.writerow(r)
    if gz:
        with gzip.open(path, 'wt') as f:
            f.write(buf.getvalue())
    else:
        open(path, 'w').write(buf.getvalue())


bars = {'FIVE_MINUTE': {}, 'ONE_HOUR': {}}
lists = []
for root in (PY, CP):
    os.makedirs(os.path.join(root, 'screeners', 'cip', 'reports', 'archive', 'history'))
    if a.settings:
        os.makedirs(os.path.join(root, 'trading'))
        json.dump({'maker_fee_pct': 0.25, 'taker_fee_pct': 0.5, 'slippage_pct': 0.1, 'split_min_reward_risk': 2.0,
                   'ladder_min_reward_risk': 3.5}, open(os.path.join(root, 'trading', 'trade_settings.json'), 'w'))
products = set()
for di, day in enumerate(days):
    picks = []
    for k, t in enumerate(template):
        r = dict(t)
        p = '%s%d-USD' % (t['Product'].split('-')[0], di % 3)
        products.add(p)
        ref = float(t['Reference_Price']) * (1 + rng.uniform(-0.2, 0.2))
        dip = rng.uniform(0.01, 0.05)
        r.update(Product=p, Trading_Day=day.isoformat(), DT_Rank=str(k + 1), Reference_Price=fmt(ref),
                 Buy_Start=fmt(ref * (1 - dip)), Add_Price=fmt(ref * (1 - 2 * dip)), Stop_Exit=fmt(ref * (1 - 3 * dip)),
                 Sell_Target_1=fmt(ref * (1 + dip)), Sell_Target_2=fmt(ref * (1 + 2 * dip)), Sell_Target_3=fmt(ref * (1 + 3 * dip)),
                 Sell_Target_4=fmt(ref * (1 + 4 * dip)) if rng.random() > 0.2 else '',
                 Entry_Style=rng.choice(['Full size', 'Scale in', 'Scale in']),
                 Reward_Risk=fmt(rng.choice([1.2, 1.8, 2.6, 4.0])), Collapse_Risk=rng.choice(['Low', 'Low', 'Medium', 'High']),
                 Direction=rng.choice(['Bullish', 'Bullish', 'Bearish', 'Neutral']),
                 Daily_Trend=rng.choice(['Bullish', 'Bearish', 'Neutral']),
                 Peak_Start_How=rng.choice([t['Peak_Start_How'], '160', '', '0']),
                 Size_Factor=rng.choice(['1.0', '0.5', '', '0']),
                 Warnings=rng.choice(['', 'Thin book', 'Thin book; Wide spread; Falling']))
        r['Peak_End_How'] = {'160': '10', '': '', '0': '168'}.get(r['Peak_Start_How'], t['Peak_End_How'])
        picks.append(r)
    stamps = [(day - datetime.timedelta(days=1), '235800'), (day, '001500'), (day, '004500')]
    rng.shuffle(stamps)
    for j, (d, hms) in enumerate(stamps[:2 + di % 2]):
        stamp = d.strftime('%Y%m%d') + '_' + hms
        folder = os.path.join('screeners', 'cip', 'reports', 'archive', 'history' if j % 2 else '')
        rows = [dict(r, Buy_Start=fmt(float(r['Buy_Start']) * (1 + 0.001 * j))) for r in picks]
        gz = (di + j) % 3 == 0
        lvl = []
        for r in rows:
            for b in lv_rows:
                if b['Product'] == template[int(r['DT_Rank']) - 1]['Product']:
                    ref = float(r['Reference_Price'])
                    o = float(template[int(r['DT_Rank']) - 1]['Reference_Price'])
                    nb = dict(b, Product=r['Product'], Trading_Day=day.isoformat(), DT_Rank=r['DT_Rank'])
                    for c in ('Buy', 'Stop', 'Sell_1', 'Sell_2'):
                        nb[c] = fmt(float(b[c]) / o * ref)
                    lvl.append(nb)
        for root in (PY, CP):
            write_csv(os.path.join(root, folder, 'cip_daytrade_top10_%s.csv' % stamp + ('.gz' if gz else '')), rows, cols, gz)
            if j != 1:   # one list's levels are missing
                write_csv(os.path.join(root, folder, 'cip_daytrade_levels_24h_%s.csv' % stamp), lvl, lv_cols)
    # the next day's list made after the flatten (Trading_Day = day + 1) also sits in the day's archive
    nxt = [dict(r, Trading_Day=(day + datetime.timedelta(days=1)).isoformat()) for r in picks[:2]]
    for root in (PY, CP):
        write_csv(os.path.join(root, 'screeners', 'cip', 'reports', 'archive', 'cip_daytrade_top10_%s_235900.csv' % day.strftime('%Y%m%d')),
                  nxt, cols)

# bars: a 5 minute random walk per coin from 2 days before the first day to NOW (one coin hourly only, one with none)
start = datetime.datetime.combine(first - datetime.timedelta(days=2), datetime.time(0), UTC)
for p in sorted(products):
    if p.startswith(template[-1]['Product'].split('-')[0]) and p.endswith('2-USD'):
        continue                                            # no bars at all: the coin is missing
    base = float(next(t['Reference_Price'] for t in template if p.startswith(t['Product'].split('-')[0])))
    price, t, rows5 = base, start, []
    while t < NOW:
        o = price
        hi = lo = o
        for _ in range(5):
            price *= math.exp(rng.gauss(0, 0.004))
            hi, lo = max(hi, price), min(lo, price)
        rows5.append({'product_id': p, 'start': t.strftime('%Y-%m-%dT%H:%M:%SZ'), 'open': o, 'high': hi, 'low': lo, 'close': price,
                      'volume': round(rng.uniform(10, 1000), 4), 'source': 'coinbase'})
        t += datetime.timedelta(minutes=5)
    hourly = []
    for i in range(0, len(rows5), 12):
        g = rows5[i:i + 12]
        hourly.append({'product_id': p, 'start': g[0]['start'], 'open': g[0]['open'], 'high': max(x['high'] for x in g),
                       'low': min(x['low'] for x in g), 'close': g[-1]['close'], 'volume': round(sum(x['volume'] for x in g), 4),
                       'source': 'coinbase'})
    if p.startswith(template[0]['Product'].split('-')[0]) and p.endswith('1-USD'):
        rows5 = rows5[:50]                                  # too few 5 minute bars: the hourly fallback
    bars['FIVE_MINUTE'][p], bars['ONE_HOUR'][p] = rows5, hourly
for g, by in bars.items():
    os.makedirs(os.path.join(BARS, g))
    for p, rows in by.items():
        with open(os.path.join(BARS, g, p + '.jsonl'), 'w') as f:
            for r in rows:
                f.write(json.dumps(r) + '\n')


class Fake:
    def candles(self, product_id, granularity='ONE_HOUR', hours=24):
        rows = bars.get(granularity.upper(), {}).get(product_id)
        if rows is None:
            raise RuntimeError('%s candles: every source failed' % product_id)
        lo = NOW.timestamp() - hours * 3600
        out = [r for r in rows if lo <= datetime.datetime.strptime(r['start'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=UTC).timestamp() < NOW.timestamp()]
        if not out:
            raise RuntimeError('%s candles: no data' % product_id)
        df = pd.DataFrame(out)
        df['start'] = pd.to_datetime(df['start'], utc=True)
        return df


bad = 0
provider = Provider(market=Fake())
for day in days + [days[-1] + datetime.timedelta(days=1)]:
    pr = pipeline.run_validation(Paths(root=__import__('pathlib').Path(PY)), provider, day, NOW)
    pipeline.run_confidence(Paths(root=__import__('pathlib').Path(PY)), NOW, 60)
    got = subprocess.run([a.bin, day.isoformat(), '--replay', BARS, '--now', str(int(NOW.timestamp()))], capture_output=True, text=True,
                         env=dict(os.environ, OCA_DATA=CP, OCAdata=CP))
    print('%s: python %d rows, %d blocks, %d missing | c++ %s' % (day, len(pr.rows), len(pr.blocks), len(pr.missing),
                                                               (got.stdout or got.stderr).strip()))
V = 'screeners/cip/validation'
for name in sorted(os.listdir(os.path.join(PY, V))):
    if not (name.endswith('.csv') or name.endswith('.jsonl') or name.endswith('.html') or name.endswith('.json')):
        continue
    x = open(os.path.join(PY, V, name)).read()
    q = os.path.join(CP, V, name)
    y = open(q).read() if os.path.exists(q) else '<missing>'
    if x == y:
        print('%s: equal (%d bytes)' % (name, len(x)))
        continue
    bad += 1
    xl, yl = x.splitlines(), y.splitlines()
    for k in range(max(len(xl), len(yl))):
        p = xl[k] if k < len(xl) else '<none>'
        r = yl[k] if k < len(yl) else '<none>'
        if p != r:
            j = next(i for i in range(min(len(p), len(r)) + 1) if i >= min(len(p), len(r)) or p[i] != r[i])
            print('%s differs at line %d char %d\n  python: ...%s\n  c++:    ...%s' % (name, k + 1, j, p[max(0, j - 150):j + 150], r[max(0, j - 150):j + 150]))
            break
print('validate parity: %d differ' % bad)
sys.exit(1 if bad else 0)
