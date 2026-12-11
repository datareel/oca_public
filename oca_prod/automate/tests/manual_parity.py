#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
manual_parity.py: the manual tickets (oca_prod cpp/oca_trader/manual.h against oca_public oca_trader/manual.py) and
the human controls (human.h against human.py) worked by both traders on the same recorded market, cycle by cycle:
trader_parity.py's run with tickets, changes, cancels, controls and commands dropped into both data folders at their
times (--tickets JSON: [{"at": "YYYY-MM-DD HH:MM", "file": "<ticket file name>", "human/<path>" or "root:<path under the data root>", "doc": {...} or
"text": "..."}]), comparing the trader's ledger, the account, the manual ledger (manual/manual.jsonl) and
manual/status.json byte for byte.

  manual_parity.py --public <oca_public python/ folder> --replay DIR --plan CSV --dir OUT --tickets JSON
                   [--start 'YYYY-MM-DD HH:MM'] [--end 'YYYY-MM-DD HH:MM'] [--every 5] [--settings JSON]

DIR holds bars/<PRODUCT>.jsonl (FIVE_MINUTE CANDLE rows) and products.jsonl (PRODUCT rows). Times are US Eastern.
Both traders run every --every minutes from --start to --end on their own data folder under OUT (OUT/py, OUT/cpp).
Writes only under OUT. Exit 0 = byte-equal.
"""

import argparse
import datetime
import json
import os
import shutil
import subprocess
import sys
from zoneinfo import ZoneInfo

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--replay', required=True)
ap.add_argument('--plan', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--start', default='2026-11-18 06:00')
ap.add_argument('--end', default='2026-11-18 23:55')
ap.add_argument('--every', type=int, default=5)
ap.add_argument('--settings', default=None)
ap.add_argument('--tickets', required=True)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_trader'))
a = ap.parse_args()
sys.path.insert(0, a.public)
os.environ.pop('OCA_TRADING_DISABLED', None)
import pandas as pd  # noqa: E402
from oca_cip.marketdata import to_ohlcv  # noqa: E402
from oca_trader.risk import KillSwitch  # noqa: E402
from oca_trader.settings import TradePaths, TradeSettings  # noqa: E402
from oca_trader.trader import Trader  # noqa: E402
from oca_trader.virtual import VirtualBroker  # noqa: E402

ET, UTC = ZoneInfo('America/New_York'), datetime.timezone.utc
read = lambda p: [json.loads(x) for x in open(p) if x.strip()]  # noqa: E731
products = read(os.path.join(a.replay, 'products.jsonl'))
bars = {f[:-6]: read(os.path.join(a.replay, 'bars', f)) for f in os.listdir(os.path.join(a.replay, 'bars'))}
for d in ('py', 'cpp'):
    shutil.rmtree(os.path.join(a.dir, d), ignore_errors=True)
    os.makedirs(os.path.join(a.dir, d, 'trading'))
settings_path = a.settings
settings = TradeSettings.load(settings_path)


def loader_at(now_utc):
    def load(product):
        rows = [r for r in bars.get(product, []) if now_utc - datetime.timedelta(hours=3)
                <= datetime.datetime.strptime(r['start'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=UTC) < now_utc]
        if not rows:
            raise RuntimeError(product + ' candles: no data')
        return to_ohlcv(pd.DataFrame(rows))
    return load


t = datetime.datetime.strptime(a.start, '%Y-%m-%d %H:%M').replace(tzinfo=ET)
end = datetime.datetime.strptime(a.end, '%Y-%m-%d %H:%M').replace(tzinfo=ET)
n = bad = 0
drops = sorted(json.load(open(a.tickets)), key=lambda d: d['at'])
while t <= end:
    naive = t.replace(tzinfo=None)
    for d in [d for d in drops if datetime.datetime.strptime(d['at'], '%Y-%m-%d %H:%M') <= naive]:
        drops.remove(d)
        for side in ('py', 'cpp'):
            # a name: a manual ticket file; a path (human/...): under the mode folder
            mdir = os.path.join(a.dir, side, 'trading/coinbase/virtual')
            f = d['file']
            path = (os.path.join(a.dir, side, f[5:]) if f.startswith('root:')          # root:db/regression/cip/human.json
                    else os.path.join(mdir, f) if '/' in f else os.path.join(mdir, 'manual/tickets', f))
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'w') as fh:
                fh.write(d['text'] if 'text' in d else json.dumps(d['doc']))
    clock = lambda: naive  # noqa: E731
    paths = TradePaths(__import__('pathlib').Path(os.path.join(a.dir, 'py')))
    paths.create('virtual')
    broker = VirtualBroker(paths.account_file('virtual'), settings, clock)
    broker.set_products(products)
    trader = Trader('virtual', settings, paths, broker, a.plan, bars_loader=loader_at(t.astimezone(UTC)), clock=clock,
                    kill=KillSwitch(paths.kill_file, env={}), sleep=lambda s: None)
    py_out = trader.cycle()
    cmd = [a.bin, 'cycle', '--mode', 'virtual', '--data-dir', os.path.join(a.dir, 'cpp'), '--replay', a.replay, '--now',
           str(int(t.timestamp())), '--plan-file', a.plan] + (['--settings-file', settings_path] if settings_path else
                                                              ['--settings-file', os.path.join(a.dir, 'none.json')])
    got = subprocess.run(cmd, capture_output=True, text=True, env={**os.environ, 'OCA_CORE': ''})
    c_out = got.stdout.strip()
    n += 1
    day = naive.strftime('%Y-%m-%d')
    files = ['trading/coinbase/virtual/%s.jsonl' % day, 'trading/coinbase/virtual/account.json', 'trading/KILL',
             'trading/coinbase/virtual/manual/manual.jsonl', 'trading/coinbase/virtual/manual/status.json']
    diff = []
    for f in files:
        pa, pb = os.path.join(a.dir, 'py', f), os.path.join(a.dir, 'cpp', f)
        # the account path differs only in the data folder's name
        ta = open(pa).read().replace(os.path.join(a.dir, 'py'), 'DATA') if os.path.exists(pa) else None
        tb = open(pb).read().replace(os.path.join(a.dir, 'cpp'), 'DATA') if os.path.exists(pb) else None
        if ta != tb:
            diff.append(f)
    if py_out != c_out:
        diff.append('summary')
    if diff:
        bad += 1
        print('%s: differs: %s' % (naive, ', '.join(diff)))
        print('   python: %s\n   c++:    %s' % (py_out, c_out))
        if got.stderr.strip():
            print('   c++ stderr:', got.stderr.strip()[-500:])
        for f in diff:
            if f == 'summary':
                continue
            pa, pb = os.path.join(a.dir, 'py', f), os.path.join(a.dir, 'cpp', f)
            la = open(pa).read().replace(os.path.join(a.dir, 'py'), 'DATA').splitlines() if os.path.exists(pa) else []
            lb = open(pb).read().replace(os.path.join(a.dir, 'cpp'), 'DATA').splitlines() if os.path.exists(pb) else []
            for i in range(max(len(la), len(lb))):
                x = la[i] if i < len(la) else '<none>'
                y = lb[i] if i < len(lb) else '<none>'
                if x != y:
                    print('   %s line %d\n     python: %s\n     c++:    %s' % (f, i + 1, x[:600], y[:600]))
                    break
        break
    t += datetime.timedelta(minutes=a.every)
events, st = {}, {}
mpath = os.path.join(a.dir, 'py', 'trading/coinbase/virtual/manual/manual.jsonl')
for r in (read(mpath) if os.path.exists(mpath) else []):
    events[r['event']] = events.get(r['event'], 0) + 1
    if r['event'] == 'ticket':
        st[r['ticket']] = r['status']
print('manual parity: %d cycles, %s; manual ledger events %s; tickets %s' % (
    n, 'byte-equal' if not bad else 'STOPPED at the first difference', json.dumps(events, sort_keys=True),
    json.dumps(sorted(st.values()))))
sys.exit(1 if bad else 0)
