#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
hold_trader_parity.py: the TAM / FAM hold trader (cpp/bin/oca_trader hold --replay, cpp/oca_trader/hold_trader.h)
against oca_public's oca_trader/hold_trader.py on a recorded market: a made-up plan book that changes step by step
(new plans, the entry, adds, a sell point, a TRIM, a closed plan, a plan waiting, a tiny move, a coin with no bars),
both traders run at each step on their own data folder (OUT/py, OUT/cpp); the account, hold_book.json, the day
ledger and the summary line compared byte for byte.

  hold_trader_parity.py --public <oca_public python/ folder> --replay DIR --dir OUT [--model fam]

DIR is trader_parity.py's (bars/<PRODUCT>.jsonl, products.jsonl). Writes only under OUT. Exit 0 = equal.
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
ap.add_argument('--dir', required=True)
ap.add_argument('--model', default='fam')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_trader'))
a = ap.parse_args()
sys.path.insert(0, a.public)
os.environ.pop('OCA_TRADING_DISABLED', None)
import pandas as pd  # noqa: E402
from oca_cip.marketdata import to_ohlcv  # noqa: E402
from oca_trader.hold_trader import HoldTrader, mode_of  # noqa: E402
from oca_trader.risk import KillSwitch  # noqa: E402
from oca_trader.settings import TradePaths, TradeSettings  # noqa: E402
from oca_trader.virtual import VirtualBroker  # noqa: E402
import dataclasses  # noqa: E402

ET, UTC = ZoneInfo('America/New_York'), datetime.timezone.utc
read = lambda p: [json.loads(x) for x in open(p) if x.strip()]  # noqa: E731
products = read(os.path.join(a.replay, 'products.jsonl'))
bars = {f[:-6]: read(os.path.join(a.replay, 'bars', f)) for f in os.listdir(os.path.join(a.replay, 'bars'))}
M = a.model


def loader_at(now_utc):
    def load(product):
        rows = [r for r in bars.get(product, []) if now_utc - datetime.timedelta(hours=3)
                <= datetime.datetime.strptime(r['start'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=UTC) < now_utc]
        if not rows:
            raise RuntimeError(product + ' candles: no data')
        return to_ohlcv(pd.DataFrame(rows))
    return load


def plan(product, issued, held, status='OPEN'):
    return {'id': '%s-%s-202611180600' % (M, product), 'product': product, 'issued_price': issued, 'status': status,
            'held': held}


# (time ET, the plan book's active plans, the closed ones)
STEPS = [
    ('2026-11-18 07:00', [plan('PROS-USD', 0.506, 0.5), plan('VVV-USD', 21.3, 0.0, 'WAITING'),
                          plan('ICNT-USD', 0.33, 0.5)], []),
    ('2026-11-18 08:00', [plan('PROS-USD', 0.506, 0.5), plan('VVV-USD', 21.3, 0.5), plan('ICNT-USD', 0.33, 0.5)], []),
    ('2026-11-18 10:00', [plan('PROS-USD', 0.506, 0.5), plan('VVV-USD', 21.3, 0.75), plan('ICNT-USD', 0.33, 1.0),
                          plan('ZORA-USD', 0.005, 0.002)], []),
    ('2026-11-18 14:00', [plan('PROS-USD', 0.506, 0.375), plan('VVV-USD', 21.3, 0.75), plan('ICNT-USD', 0.33, 1.0),
                          plan('NOBARS-USD', 1.0, 0.5)], []),
    ('2026-11-18 18:00', [plan('PROS-USD', 0.506, 0.25), plan('VVV-USD', 21.3, 0.5)],
     [plan('ICNT-USD', 0.33, 1.0, 'CLOSED')]),
    ('2026-11-18 20:00', [plan('VVV-USD', 21.3, 0.5)], [plan('PROS-USD', 0.506, 0.25, 'STOPPED'),
                                                         plan('ICNT-USD', 0.33, 1.0, 'CLOSED')]),
    ('2026-11-18 20:05', [plan('VVV-USD', 21.3, 0.5)], [plan('PROS-USD', 0.506, 0.25, 'STOPPED')]),
]

for d in ('py', 'cpp'):
    shutil.rmtree(os.path.join(a.dir, d), ignore_errors=True)
    os.makedirs(os.path.join(a.dir, d, 'trading'))
    os.makedirs(os.path.join(a.dir, d, 'screeners', M, 'reports'))
settings = TradeSettings()
bad = 0
for at, active, closed in STEPS:
    t = datetime.datetime.strptime(at, '%Y-%m-%d %H:%M').replace(tzinfo=ET)
    naive = t.replace(tzinfo=None)
    book = {'active': {p['product']: p for p in active}, 'closed': closed, 'cooldown': {}}
    for d in ('py', 'cpp'):
        with open(os.path.join(a.dir, d, 'screeners', M, 'reports', '%s_plans.json' % M), 'w') as f:
            json.dump(book, f)
    clock = lambda: naive  # noqa: E731
    paths = TradePaths(__import__('pathlib').Path(os.path.join(a.dir, 'py')))
    paths.create(mode_of(M))
    s2 = dataclasses.replace(settings, virtual_cash=settings.hold_virtual_cash)
    broker = VirtualBroker(paths.mode_dir(mode_of(M)) / 'account.json', s2, clock)
    broker.set_products(products)
    ht = HoldTrader(M, settings, paths, clock, loader_at(t.astimezone(UTC)), KillSwitch(paths.kill_file, env={}), broker=broker)
    py_out = ht.run()
    got = subprocess.run([a.bin, 'hold', '--model', M, '--data-dir', os.path.join(a.dir, 'cpp'), '--replay', a.replay, '--now',
                          str(int(t.timestamp())), '--settings-file', os.path.join(a.dir, 'none.json')],
                         capture_output=True, text=True, env={**os.environ, 'OCA_CORE': ''})
    c_out = got.stdout.strip()
    day = naive.strftime('%Y-%m-%d')
    diff = []
    for f in ['trading/coinbase/virtual_%s/%s.jsonl' % (M, day), 'trading/coinbase/virtual_%s/account.json' % M,
              'trading/coinbase/virtual_%s/hold_book.json' % M]:
        pa, pb = os.path.join(a.dir, 'py', f), os.path.join(a.dir, 'cpp', f)
        ta = open(pa).read().replace(os.path.join(a.dir, 'py'), 'DATA') if os.path.exists(pa) else None
        tb = open(pb).read().replace(os.path.join(a.dir, 'cpp'), 'DATA') if os.path.exists(pb) else None
        if ta != tb:
            diff.append(f)
            la, lb = (ta or '').splitlines(), (tb or '').splitlines()
            for i in range(max(len(la), len(lb))):
                x, y = (la[i] if i < len(la) else '<none>'), (lb[i] if i < len(lb) else '<none>')
                if x != y:
                    print('   %s line %d\n     python: %s\n     c++:    %s' % (f, i + 1, x[:400], y[:400]))
                    break
    if py_out != c_out:
        diff.append('summary')
        print('   python: %s\n   c++:    %s %s' % (py_out, c_out, got.stderr.strip()[-300:]))
    if diff:
        bad += 1
        print('%s: differs: %s' % (at, ', '.join(diff)))
        break
    print('%s: %s' % (at, py_out[:160]))
print('hold trader parity: %d steps, %s' % (len(STEPS), 'byte-equal' if not bad else 'STOPPED at the first difference'))
sys.exit(1 if bad else 0)
