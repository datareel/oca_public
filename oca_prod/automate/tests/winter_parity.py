#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
winter_parity.py: cpp/bin/oca_winter (cpp/oca_winter/oca_winter.cpp) against oca_public's python3 -m oca_winter on
the same synthetic data root: after every cycle the book (trading/coinbase/virtual_winter/account.json and the day
files) must be the same bytes. Cases: the trend short, the flush long with and without the open interest filter, the
funding short, max_open, stale bars, the stops and the hold time; the AI shorts (12/09: ai_shorts): a plan's short
filled at its sell price and a gap over it, one not reached, one on a coin with no perpetual, a newer plan moving an
open short's stop and target, a cover, the target, hold_hours, the KILL file, the policy cap on the size, and ai_shorts
off (the plan's shorts ignored); the 12/21 fill rule (the unbroken run of plans at one price, no reopen from a bar
before the last close, a replay reads only the plans so far).

  winter_parity.py --public <oca_public python/ folder> --dir OUT [--bin cpp/bin/oca_winter]

Writes only under OUT. Exit 0 = equal.
"""

import argparse
import datetime
import json
import math
import os
import random
import shutil
import subprocess
import sys
from zoneinfo import ZoneInfo

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_winter'))
a = ap.parse_args()
ET = ZoneInfo('America/New_York')
UTC = datetime.timezone.utc
T0 = int(datetime.datetime(2026, 12, 9, 17, 0, tzinfo=UTC).timestamp())     # 12:00 ET: "now" of the first cycle


def iso_utc(t):
    return datetime.datetime.fromtimestamp(t, UTC).strftime('%Y-%m-%dT%H:%M:%SZ')


def et_day(t):
    return datetime.datetime.fromtimestamp(t, ET).date().isoformat()


def et_text(t):
    return datetime.datetime.fromtimestamp(t, ET).strftime('%Y-%m-%dT%H:%M:%S')


def write_lines(path, rows):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'a') as f:
        for r in rows:
            f.write(json.dumps(r) + '\n')


def make_root(root, ai_on=True, winter=None, kill=False, cap=None):
    """A data root with 5 days of hourly and 2 days of 5 minute bars for 5 perpetual coins and one spot-only coin."""
    rnd = random.Random(7)
    var = os.path.join(root, 'var', 'oca_market')
    coins = {'BTC': 90000.0, 'ETH': 3000.0, 'SOL': 140.0, 'DOGE': 0.14, 'XRP': 2.0, 'PAXG': 4000.0, 'NOPE': 1.0}
    end = T0 + 6 * 3600
    for root_name, p0 in coins.items():
        product = root_name + '-USD'
        price = p0
        # hourly bars: from T0-120h; ETH falls steadily (trend short), SOL flushes in the last 4 hours, others drift
        h_rows = {}
        for t in range(T0 - 120 * 3600, end, 3600):
            drift = {'ETH': -0.004, 'SOL': 0.0005}.get(root_name, 0.0)
            if root_name == 'SOL' and T0 - 4 * 3600 <= t < T0:
                drift = -0.03
            o = price
            c = price * (1 + drift + rnd.uniform(-0.002, 0.002))
            hi, lo = max(o, c) * 1.002, min(o, c) * 0.998
            h_rows.setdefault(et_day(t), []).append({'start': iso_utc(t), 'open': o, 'high': hi, 'low': lo, 'close': c,
                                                     'volume': 1000.0})
            price = c
        for d, rows in h_rows.items():
            write_lines(os.path.join(var, 'candles', 'ONE_HOUR', d, product + '.jsonl'), rows)
        # 5 minute bars from T0-24h to the end, around the newest hourly close, with a spike up at T0+40m and a
        # slide later (the AI shorts' fills, stops and targets)
        m_rows = {}
        last = price
        base = h_rows[et_day(T0 - 3600)][-1]['close'] if h_rows.get(et_day(T0 - 3600)) else price
        px = base
        for t in range(T0 - 24 * 3600, end, 300):
            o = px
            step = rnd.uniform(-0.002, 0.002)
            if T0 + 30 * 60 <= t < T0 + 50 * 60:
                step = 0.006                    # a spike: the AI's sell prices fill
            elif T0 + 2 * 3600 <= t < T0 + 3 * 3600:
                step = -0.008                   # a slide: targets
            c = o * (1 + step)
            hi, lo = max(o, c) * 1.001, min(o, c) * 0.999
            m_rows.setdefault(et_day(t), []).append({'start': iso_utc(t), 'open': o, 'high': hi, 'low': lo, 'close': c,
                                                     'volume': 50.0})
            px = c
        for d, rows in m_rows.items():
            write_lines(os.path.join(var, 'candles', 'FIVE_MINUTE', d, product + '.jsonl'), rows)
    # the perpetuals: hourly snapshots, funding a walk with a spike on DOGE, open interest a daily figure
    f_rows = {}
    for t in range(T0 - 96 * 3600, end, 3600):
        for r in ('BTC', 'ETH', 'SOL', 'DOGE', 'XRP', 'PAXG'):
            f = 0.00001 * (1 + 0.3 * math.sin(t / 7200.0 + len(r)))
            if r == 'DOGE' and t >= T0 - 3600:
                f = 0.0002
            oi = 1e6 * (1 + 0.01 * ((t // 86400) % 5)) * (0.9 if r == 'SOL' and t >= T0 - 20 * 3600 else 1)
            f_rows.setdefault(et_day(t), []).append({'timestamp_utc': iso_utc(t + 120), 'root': r, 'perpetual': True,
                                                     'funding_rate': f, 'open_interest': oi})
        f_rows.setdefault(et_day(t), []).append({'timestamp_utc': iso_utc(t + 120), 'root': 'CDEX', 'perpetual': True})
    for d, rows in f_rows.items():
        write_lines(os.path.join(var, 'futures', d + '.jsonl'), rows)
    tr = os.path.join(root, 'trading')
    os.makedirs(tr, exist_ok=True)
    json.dump({'ai_shorts': ai_on}, open(os.path.join(tr, 'trade_settings.json'), 'w'))
    if winter is not None:
        json.dump(winter, open(os.path.join(tr, 'winter_settings.json'), 'w'))
    ag = os.path.join(root, 'agent', et_day(T0))
    os.makedirs(ag, exist_ok=True)
    if kill:
        open(os.path.join(root, 'agent', 'KILL'), 'w').write('test\n')
    if cap:
        json.dump({'caps': {'max_position_dollars': cap}, 'history': []}, open(os.path.join(root, 'agent', 'policy.json'), 'w'))


def plan(root, t, entries, status='applied'):
    write_lines(os.path.join(root, 'agent', et_day(t), 'decisions.jsonl'),
                [{'time': et_text(t), 'point': 'trade_plan', 'status': status, 'entries': entries}])


def last_close(root, product, t):
    d = os.path.join(root, 'var', 'oca_market', 'candles', 'FIVE_MINUTE', et_day(t), product + '.jsonl')
    c = None
    for line in open(d):
        j = json.loads(line)
        if datetime.datetime.strptime(j['start'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=UTC).timestamp() + 300 <= t:
            c = j['close']
    return c


def book_files(root):
    d = os.path.join(root, 'trading', 'coinbase', 'virtual_winter')
    out = {}
    if os.path.isdir(d):
        for n in sorted(os.listdir(d)):
            out[n] = open(os.path.join(d, n), 'rb').read()
    return out


fails = 0


def case(name, setup, steps):
    """setup(root) builds the root; steps: [(now, fn or None)] where fn(root) changes the root before that cycle."""
    global fails
    roots = {}
    for side in ('cpp', 'py'):
        r = os.path.join(a.dir, name, side)
        shutil.rmtree(r, ignore_errors=True)
        os.makedirs(r)
        setup(r)
        roots[side] = r
    for i, (now, fn) in enumerate(steps):
        outs = {}
        for side, r in roots.items():
            if fn:
                fn(r)
            env = dict(os.environ, OCA_DATA=r, OCAvar=os.path.join(r, 'var'),
                       PYTHONPATH=os.path.abspath(a.public))
            env.pop('OCA_CORE', None)
            argv = [a.bin, 'cycle', '--now', str(now)] if side == 'cpp' else \
                [sys.executable, '-m', 'oca_winter', 'cycle', '--now', str(now)]
            p = subprocess.run(argv, env=env, capture_output=True, text=True, timeout=120)
            outs[side] = (p.returncode, p.stdout.strip(), p.stderr.strip()[-400:])
        fc, fp = book_files(roots['cpp']), book_files(roots['py'])
        same = outs['cpp'][:2] == outs['py'][:2] and fc == fp
        print('%-4s %s step %d: %s' % ('ok' if same else 'FAIL', name, i, outs['cpp'][1]))
        if not same:
            fails += 1
            print('   cpp:', outs['cpp'])
            print('   py: ', outs['py'])
            for n in sorted(set(fc) | set(fp)):
                if fc.get(n) != fp.get(n):
                    print('   differs:', n)
                    a_l = (fc.get(n) or b'').decode().splitlines()
                    b_l = (fp.get(n) or b'').decode().splitlines()
                    for x, y in zip(a_l, b_l):
                        if x != y:
                            print('     cpp', x[:300])
                            print('     py ', y[:300])
                            break
                    if len(a_l) != len(b_l):
                        print('     lines', len(a_l), len(b_l))
            return


# the winter setups (all on, the OI filter and the funding short too), max_open 2, then the hold time and stops
case('winter', lambda r: make_root(r, ai_on=False, winter={'oi_flush_filter': True, 'funding_short': True, 'max_open': 2}),
     [(T0 + 60, None), (T0 + 600, None), (T0 + 3600 + 60, None), (T0 + 3 * 3600 + 60, None), (T0 + 6 * 3600 - 60, None)])
case('winter_plain', lambda r: make_root(r, ai_on=False, winter={}),
     [(T0 + 60, None), (T0 + 3600 + 60, None), (T0 + 5 * 3600, None)])
# stale bars: the cycle 5 hours after the newest bar opens nothing
case('stale', lambda r: make_root(r, ai_on=False, winter={}), [(T0 + 10 * 3600, None)])


# the AI shorts on a book with the winter setups off
def ai_setup(kill=False, cap=None, ai_on=True):
    def f(r):
        make_root(r, ai_on=ai_on, winter={'trend_short': False, 'flush_long': False}, kill=kill, cap=cap)
        btc = last_close(r, 'BTC-USD', T0 + 300)
        eth = last_close(r, 'ETH-USD', T0 + 300)
        xrp = last_close(r, 'XRP-USD', T0 + 300)
        plan(r, T0 + 300, [
            {'product': 'BTC-USD', 'side': 'short', 'sell': btc * 1.01, 'stop': btc * 1.05, 'target': btc * 0.985,
             'dollars': 1500.0, 'reason': 'spike sell'},
            {'product': 'ETH-USD', 'side': 'short', 'sell': eth * 0.999, 'stop': eth * 1.2, 'target': eth * 0.5,
             'hold_hours': 2.5, 'reason': 'at market, hold 2.5h'},
            {'product': 'XRP-USD', 'side': 'short', 'sell': xrp * 1.5, 'stop': xrp * 2, 'target': xrp * 0.9},
            {'product': 'NOPE-USD', 'side': 'short', 'sell': 1.0, 'stop': 2.0, 'target': 0.5},
            {'product': 'SOL-USD', 'buy': 100.0, 'stop': 90.0, 'target': 120.0},
        ])
    return f


def newer_plan(r):
    btc = last_close(r, 'BTC-USD', T0 + 90 * 60)
    plan(r, T0 + 90 * 60, [
        {'product': 'BTC-USD', 'side': 'short', 'sell': btc, 'stop': btc * 1.03, 'target': btc * 0.97, 'hold_hours': 3.0},
        {'product': 'ETH-USD', 'side': 'short', 'cover': True},
        {'product': 'DOGE-USD', 'side': 'short', 'sell': 0.0001, 'stop': 1.0, 'target': 0.00005},
    ])


def refused_plan(r):
    plan(r, T0 + 100 * 60, [{'product': 'SOL-USD', 'side': 'short', 'sell': 1.0, 'stop': 2.0, 'target': 0.5}], status='refused')


steps = [(T0 + 600, None), (T0 + 3600, None), (T0 + 95 * 60, newer_plan), (T0 + 105 * 60, refused_plan),
         (T0 + 150 * 60, None), (T0 + 4 * 3600, None), (T0 + 6 * 3600 - 60, None)]
case('ai_shorts', ai_setup(), steps)
case('ai_shorts_cap', ai_setup(cap=800.0), steps[:3])
case('ai_shorts_kill', ai_setup(kill=True), steps[:2])
case('ai_shorts_off', ai_setup(ai_on=False), steps[:2])
# 12/21 fix: an AI short works from the first plan of the unbroken run naming the same coin and sell price (plans every
# 5 minutes; the spike comes before the newest plan), a later plan of the day (a replay) is not read yet, the run broken
# by a new price, and after the close no bar before it reopens the short
def run_setup(r):
    make_root(r, ai_on=True, winter={'trend_short': False, 'flush_long': False})
    btc = last_close(r, 'BTC-USD', T0 + 300)
    eth = last_close(r, 'ETH-USD', T0 + 300)
    for k in range(1, 13):
        t = T0 + k * 300
        plan(r, t, [{'product': 'BTC-USD', 'side': 'short', 'sell': btc * 1.01, 'stop': btc * 1.05, 'target': btc * 1.0,
                     'reason': 'run %d' % k},
                    {'product': 'ETH-USD', 'side': 'short', 'sell': eth * (1.01 if k < 12 else 1.011), 'stop': eth * 1.05,
                     'target': eth * 0.99}])
    plan(r, T0 + 5 * 3600, [{'product': 'XRP-USD', 'side': 'short', 'sell': 0.0001, 'stop': 9.0, 'target': 0.00005}])


def run_more(r):
    btc = last_close(r, 'BTC-USD', T0 + 300)
    for t in (T0 + 150 * 60, T0 + 155 * 60):
        plan(r, t, [{'product': 'BTC-USD', 'side': 'short', 'sell': btc * 1.01, 'stop': btc * 1.05, 'target': btc * 1.0}])


case('ai_shorts_run', run_setup, [(T0 + 65 * 60, None), (T0 + 140 * 60, None), (T0 + 160 * 60, run_more),
                                  (T0 + 4 * 3600, None), (T0 + 5 * 3600 + 600, None)])
print('winter parity: %s' % ('all equal' if not fails else '%d case(s) differ' % fails))
sys.exit(1 if fails else 0)
