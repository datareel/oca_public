#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
similar_parity.py: oca_prod's similar.h (cpp/bin/similar_test) against oca_public's oca_trader.similar on the same
inputs: the history (every past closed trade and entered validation record with its features) and the summaries of a
set of setups, line for line. Inputs: a mode folder of ledgers, a learning.jsonl and a regime_history.jsonl, by
default production's (read only), plus a synthetic folder made under OUT.

  similar_parity.py --public <oca_public python/ folder> --dir OUT [--data OCA_DATA] [--today YYYY-MM-DD]

Writes only under OUT. Exit 0 = equal.
"""

import argparse
import itertools
import json
import os
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--data', default=os.environ.get('OCA_DATA', ''))
ap.add_argument('--today', default='2026-11-24')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/similar_test'))
a = ap.parse_args()
sys.path.insert(0, a.public)
from oca_trader import similar as S  # noqa: E402

os.makedirs(a.dir, exist_ok=True)


def setups():
    out = []
    for score, risk, style, dt, it, mc, reg, hour in itertools.product(
            (None, 29.5, 37.1, 45, 63.0), ('Low', 'Moderate', 'High', None), ('Scale in', 'Full size'),
            ('Bearish', 'Bullish', None), ('Bullish', 'Neutral'), ('bot', 'panic', None), ('bear', 'winter', None),
            (2, 10, 22, None)):
        row = {'Day_Trade_Score': score, 'Collapse_Risk': risk, 'Entry_Style': style, 'Daily_Trend': dt,
               'Intraday_Trend': it, 'Market_Character': mc}
        k = len(out)
        out.append({'row': {k2: v for k2, v in row.items() if v is not None}, 'regime': reg, 'hour': hour,
                    'fear_greed': (None, 11, 50, 85)[k % 4], 'news': k % 3})
    return out[::7]


def synthetic(root):
    mdir = os.path.join(root, 'virtual')
    os.makedirs(mdir, exist_ok=True)
    reads = {'Day_Trade_Score': 37.1, 'Collapse_Risk': 'Moderate', 'Entry_Style': 'Scale in', 'Daily_Trend': 'Bearish',
             'Intraday_Trend': 'Bullish', 'Market_Character': 'panic'}
    for day, prices in (('2026-11-20', (100.0, 95.0)), ('2026-11-21', (10.0, 10.4)), ('2026-11-22', (5.0, 4.9))):
        rows = [{'time': day + 'T%02d:00:00' % (3 + len(prices)), 'event': 'entry_mode', 'product': 'AAA-USD',
                 'mode': 'full', 'reads': reads}]
        for cid, side, px, fee, purpose in (('b1', 'BUY', prices[0], 4.0, 'entry'), ('x1', 'SELL', prices[1], 5.7, 'exit')):
            rows.append({'time': day + 'T10:00:00', 'event': 'placed', 'order_id': 'v' + cid, 'version': 1,
                         'intent': {'product': 'AAA-USD', 'leg': cid, 'side': side, 'order_type': 'LIMIT',
                                    'base_size': 10, 'client_order_id': cid, 'limit_price': px, 'stop_price': None,
                                    'purpose': purpose}})
            rows.append({'time': day + 'T11:00:00', 'event': 'status', 'client_order_id': cid, 'product': 'AAA-USD',
                         'status': 'FILLED', 'filled_qty': 10, 'filled_price': px, 'fee': fee})
        with open(os.path.join(mdir, day + '.jsonl'), 'w') as f:
            f.write(''.join(json.dumps(r) + '\n' for r in rows) + '{"torn')
    with open(os.path.join(root, 'learning.jsonl'), 'w') as f:
        f.write(json.dumps({'trading_day': '2026-11-21', 'product': 'B', 'entered': True, 'net_pct': 0.02,
                            'features': {'Day_Trade_Score': 33.0, 'Collapse_Risk': 'Moderate'}}) + '\n')
        f.write(json.dumps({'trading_day': '2026-11-21', 'entered': False, 'net_pct': None}) + '\nnot json\n')
        f.write(json.dumps({'trading_day': '2026-11-30', 'entered': True, 'net_pct': -0.1, 'features': {}}) + '\n')
    with open(os.path.join(root, 'regime_history.jsonl'), 'w') as f:
        f.write(json.dumps({'last_date': '2026-11-19', 'state': 'bear'}) + '\n'
                + json.dumps({'last_date': '2026-11-22', 'state': 'winter'}) + '\n')
    return mdir, os.path.join(root, 'learning.jsonl'), os.path.join(root, 'regime_history.jsonl')


def py_lines(mdir, today, learning, hist, qs):
    h = S.history(mdir, today, learning, hist)
    out = [json.dumps({'source': x['source'], 'day': x['day'], 'product': x['product'], 'net_pct': x['net_pct'],
                       'features': {k: x['features'][k] for k in S.FEATURES}}) for x in h]
    for q in qs:
        s = S.summarize(S.features(q['row'], q['regime'], q['hour']), h)
        fg = q['fear_greed'] if q['fear_greed'] is not None else -1
        ch = q['row'].get('Market_Character')
        s['conditions'] = S.conditions(q['regime'] or '', fg, ch if isinstance(ch, str) else '', q['news'], s)
        out.append(json.dumps(s))
    return out


bad = 0
qs = setups()
cases = [('synthetic',) + synthetic(os.path.join(a.dir, 'synthetic'))]
if a.data and os.path.isdir(os.path.join(a.data, 'trading', 'coinbase', 'virtual')):
    cases.append(('production', os.path.join(a.data, 'trading', 'coinbase', 'virtual'),
                  os.path.join(a.data, 'screeners', 'cip', 'validation', 'learning.jsonl'),
                  os.path.join(a.data, 'var', 'oca_market', 'regime_history.jsonl')))
for name, mdir, learning, hist in cases:
    want = py_lines(mdir, a.today, learning, hist, qs)
    stdin = ''.join(json.dumps(q) + '\n' for q in qs)
    got = subprocess.run([a.bin, mdir, a.today, learning, hist], input=stdin, capture_output=True, text=True)
    lines = got.stdout.splitlines()
    diff = [k for k in range(max(len(want), len(lines))) if (want[k] if k < len(want) else None) != (lines[k] if k < len(lines) else None)]
    if got.returncode or diff:
        bad += 1
        k = diff[0] if diff else 0
        print('  %s line %d\n    python: %s\n    c++:    %s %s' % (name, k + 1, want[k] if k < len(want) else '<none>',
                                                          lines[k] if k < len(lines) else '<none>', got.stderr[:200]))
    print('%s: %d history, %d setups, %s' % (name, len(want) - len(qs), len(qs), 'equal' if not diff and not got.returncode else 'differ'))
print('similar parity: %d case(s) differ' % bad)
sys.exit(1 if bad else 0)
