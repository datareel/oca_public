#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
shorts_parity.py: oca_prod's C++ short trader (cpp/bin/oca_shorts --replay) against oca_public's oca_trader.shorts on
the same recorded futures market, cycle by cycle: the futures ledger, the virtual futures account and each summary.

  shorts_parity.py --public <oca_public python/ folder> --replay DIR --plan CSV --dir OUT
                   [--start 'YYYY-MM-DD HH:MM'] [--end ...] [--every 5] [--settings JSON]

DIR holds bars/<FUTURES PRODUCT>.jsonl (5 minute CANDLE rows) and futures.jsonl (FUTURE rows). The Python side
iterates its products in sorted order (shorts.py iterates a set, whose order Python does not fix; the C++ sorts).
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
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_shorts'))
a = ap.parse_args()
sys.path.insert(0, a.public)
import pandas as pd  # noqa: E402
from oca_cip.marketdata import to_ohlcv  # noqa: E402
from oca_trader import shorts  # noqa: E402
from oca_trader.settings import TradePaths, TradeSettings  # noqa: E402
from oca_trader.virtual_futures import VirtualFuturesBroker  # noqa: E402

_orig_update = shorts.ShortTrader._update
shorts.ShortTrader._update = lambda self, products: _orig_update(self, sorted(products))
ET, UTC = ZoneInfo('America/New_York'), datetime.timezone.utc
read = lambda p: [json.loads(x) for x in open(p) if x.strip()]  # noqa: E731
futures = read(os.path.join(a.replay, 'futures.jsonl'))
bars = {f[:-6]: read(os.path.join(a.replay, 'bars', f)) for f in os.listdir(os.path.join(a.replay, 'bars'))}
for d in ('py', 'cpp'):
    shutil.rmtree(os.path.join(a.dir, d), ignore_errors=True)
    os.makedirs(os.path.join(a.dir, d, 'trading'))
settings = TradeSettings.load(a.settings)
candidates = pd.read_csv(a.plan).to_dict(orient='records')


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
while t <= end:
    naive = t.replace(tzinfo=None)
    clock = lambda: naive  # noqa: E731
    tp = TradePaths(__import__('pathlib').Path(os.path.join(a.dir, 'py')))
    broker = VirtualFuturesBroker(tp.root / 'coinbase' / 'virtual_futures' / 'account.json', settings, clock, futures)
    trader = shorts.ShortTrader(settings, tp, broker, clock, loader_at(t.astimezone(UTC)))
    try:
        py_out = trader.cycle(candidates, futures)
    except Exception as error:  # noqa: BLE001
        py_out = 'EXCEPTION %s' % error
    cmd = [a.bin, 'cycle', '--data-dir', os.path.join(a.dir, 'cpp'), '--replay', a.replay, '--now', str(int(t.timestamp())),
           '--plan', a.plan, '--settings-file', a.settings or os.path.join(a.dir, 'none.json')]
    got = subprocess.run(cmd, capture_output=True, text=True)
    c_out = got.stdout.strip()
    n += 1
    day = naive.strftime('%Y-%m-%d')
    diff = []
    for f in ('trading/coinbase/virtual_futures/%s.jsonl' % day, 'trading/coinbase/virtual_futures/account.json'):
        pa, pb = os.path.join(a.dir, 'py', f), os.path.join(a.dir, 'cpp', f)
        ta = open(pa).read() if os.path.exists(pa) else None
        tb = open(pb).read() if os.path.exists(pb) else None
        if ta != tb:
            diff.append(f)
            la, lb = (ta or '').splitlines(), (tb or '').splitlines()
            for i in range(max(len(la), len(lb))):
                x = la[i] if i < len(la) else '<none>'
                y = lb[i] if i < len(lb) else '<none>'
                if x != y:
                    print('   %s line %d\n     python: %s\n     c++:    %s' % (f, i + 1, x[:500], y[:500]))
                    break
    if py_out != c_out:
        diff.append('summary')
    if diff:
        bad += 1
        print('%s: differs: %s\n   python: %s\n   c++:    %s %s' % (naive, ', '.join(diff), py_out, c_out, got.stderr[-300:]))
        break
    t += datetime.timedelta(minutes=a.every)
events = {}
p = os.path.join(a.dir, 'py', 'trading/coinbase/virtual_futures')
for f in os.listdir(p):
    if f.endswith('.jsonl'):
        for r in read(os.path.join(p, f)):
            events[r['event']] = events.get(r['event'], 0) + 1
print('shorts parity: %d cycles, %s; ledger events %s' % (n, 'byte-equal' if not bad else 'STOPPED at the first difference',
                                                          json.dumps(events, sort_keys=True)))
sys.exit(1 if bad else 0)
