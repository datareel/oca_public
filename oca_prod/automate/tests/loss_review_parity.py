#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
loss_review_parity.py: cpp/bin/oca_loss_review --replay against oca_public's oca_trader.loss_review.review on the same
ledgers, bars, news and regime history: losses/<day>.jsonl and <day>.md of both books byte for byte, run after run.

Scenarios:
  synthetic  oca_public's test ledgers (a flattened long loss, a stopped short, a short win) on made-up bars
  real       losing long trips on several coins and a losing short, on real recorded 5 minute and hourly bars of a
             data root (--bars-root: its var/oca_market/candles/<GRAN>/<day>/<P>.jsonl), with made-up news items for
             those coins and a regime history line
Runs per scenario: a review inside the after-exit window (not final), after it (final), again (final kept), --force.

  loss_review_parity.py --public <oca_public python/ folder> --dir OUT [--bars-root ROOT --day YYYY-MM-DD]
Writes only under OUT. Exit 0 = equal.
"""

import argparse
import datetime
import filecmp
import json
import os
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--bars-root', default=None)
ap.add_argument('--day', default=None)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_loss_review'))
a = ap.parse_args()
for k in ('OCAvar', 'OCAetc', 'OCAtrading', 'OCA_CORE', 'OCA_CORE_MAIN_DATA'):
    os.environ.pop(k, None)
sys.path.insert(0, a.public)
sys.path.insert(0, os.path.join(a.public, 'oca_trader', 'tests'))
import pandas as pd  # noqa: E402
from oca_trader import loss_review as LR  # noqa: E402

ET = 'America/New_York'
bad = same = 0


def write_jsonl(path, rows):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        for r in rows:
            f.write(json.dumps(r) + '\n')


def scenario(name, day, ledgers, bar_files, news=None, regime=None, nows=()):
    """ledgers: {book: records}; bar_files: {(product, gran): rows}."""
    global bad, same
    base = os.path.join(a.dir, name)
    shutil.rmtree(base, ignore_errors=True)
    rep = os.path.join(base, 'replay')
    for (p, g), rows in bar_files.items():
        write_jsonl(os.path.join(rep, 'bars', '%s_%s.jsonl' % (p, g)), rows)
    roots = {s: os.path.join(base, s) for s in ('py', 'cpp')}
    for r in roots.values():
        for book, recs in ledgers.items():
            write_jsonl(os.path.join(r, 'trading', 'coinbase', book, '%s.jsonl' % day), recs)
        if news:
            for d, items in news.items():
                write_jsonl(os.path.join(r, 'var', 'oca_news', '%s.jsonl' % d), items)
        if regime:
            write_jsonl(os.path.join(r, 'var', 'oca_market', 'regime_history.jsonl'), regime)

    def loader(product, gran, start, end):
        rows = bar_files.get((product, gran))
        if rows is None:
            raise RuntimeError('no data')
        return [r for r in rows if start <= pd.Timestamp(r['start']) < end]

    for i, (now, force) in enumerate(nows):
        os.environ['OCA_DATA'] = roots['py']
        LR.review(day, 'virtual', env={'OCA_DATA': roots['py']}, bars=loader, now=now, force=force,
                  trading=os.path.join(roots['py'], 'trading'))
        args = [a.bin, '--day', day, '--mode', 'virtual', '--replay', rep, '--now', str(int(now.timestamp()))] + \
            (['--force'] if force else [])
        got = subprocess.run(args, capture_output=True, text=True, env=dict(os.environ, OCA_DATA=roots['cpp']))
        if got.returncode:
            print('  %s run %d: c++ failed: %s' % (name, i + 1, got.stderr.strip()))
            bad += 1
            return
        for book in ledgers:
            for ext in ('jsonl', 'md'):
                pa, pb = (os.path.join(roots[s], 'trading', 'coinbase', book, 'losses', '%s.%s' % (day, ext)) for s in ('py', 'cpp'))
                if not os.path.exists(pa) and not os.path.exists(pb):
                    continue
                if os.path.exists(pa) and os.path.exists(pb) and filecmp.cmp(pa, pb, shallow=False):
                    same += 1
                    continue
                bad += 1
                la = open(pa).read().splitlines() if os.path.exists(pa) else ['<missing>']
                lb = open(pb).read().splitlines() if os.path.exists(pb) else ['<missing>']
                for k in range(max(len(la), len(lb))):
                    x, y = (la[k] if k < len(la) else '<none>'), (lb[k] if k < len(lb) else '<none>')
                    if x != y:
                        c = next((j for j in range(min(len(x), len(y))) if x[j] != y[j]), min(len(x), len(y)))
                        c = max(0, c - 100)
                        print('  %s run %d %s/%s line %d col %d\n    python: %s\n    c++:    %s' % (name, i + 1, book, ext, k + 1, c,
                                                                                            x[c:c + 300], y[c:c + 300]))
                        break
    print('%s: %s' % (name, 'done'))


# ---- synthetic: oca_public's test fixtures ----
import test_loss_review as T  # noqa: E402
syn_bars = {}
for p in ('AAA-USD', 'BBB-USD', 'BTC-USD'):
    syn_bars[(p, 'FIVE_MINUTE')] = T.bars(p, p0=50000.0, step=-10.0) if p == 'BTC-USD' else T.bars(p)
scenario('synthetic', '2026-11-17', {'virtual': T.LEDGER, 'virtual_futures': T.SHORTS}, syn_bars,
         nows=[(pd.Timestamp('2026-11-17 23:58', tz=ET), False), (pd.Timestamp('2026-11-18 01:00', tz=ET), False),
               (pd.Timestamp('2026-11-18 02:00', tz=ET), False), (pd.Timestamp('2026-11-18 03:00', tz=ET), True)])

# ---- real bars ----
if a.bars_root and a.day:
    day = a.day
    d0 = datetime.date.fromisoformat(day)
    cand = os.path.join(a.bars_root, 'var', 'oca_market', 'candles')

    def rows_of(p, g, days):
        out = []
        for d in days:
            f = os.path.join(cand, g, d.isoformat(), '%s.jsonl' % p)
            if os.path.exists(f):
                out += [json.loads(x) for x in open(f) if x.strip()]
        return out
    five_days = [d0 - datetime.timedelta(days=1), d0]
    hour_days = [d0 - datetime.timedelta(days=k) for k in (3, 2, 1, 0)]
    coins = [p for p in sorted(os.listdir(os.path.join(cand, 'FIVE_MINUTE', day))) if p.endswith('.jsonl')]
    coins = [p[:-6] for p in coins if p != 'BTC-USD.jsonl'][:int(os.environ.get('LR_COINS', '6'))]
    bars = {('BTC-USD', 'FIVE_MINUTE'): rows_of('BTC-USD', 'FIVE_MINUTE', five_days),
            ('BTC-USD', 'ONE_HOUR'): rows_of('BTC-USD', 'ONE_HOUR', hour_days)}
    led, news = [{'time': '%sT00:01:00' % day, 'event': 'start_of_day', 'cash': 10000}], {day: []}
    shorts = []
    for k, p in enumerate(coins):
        bars[(p, 'FIVE_MINUTE')] = rows_of(p, 'FIVE_MINUTE', five_days)
        bars[(p, 'ONE_HOUR')] = rows_of(p, 'ONE_HOUR', hour_days)
        today = [r for r in bars[(p, 'FIVE_MINUTE')] if pd.Timestamp(r['start']).tz_convert(ET).date() == d0]
        if len(today) < 200:
            continue
        i_in, i_out = 100 + (7 * k) % 60, 170 + (11 * k) % 100
        if i_out >= len(today):
            continue
        t_in = pd.Timestamp(today[i_in]['start']).tz_convert(ET) + pd.Timedelta(minutes=7)
        t_out = pd.Timestamp(today[i_out]['start']).tz_convert(ET) + pd.Timedelta(minutes=3)
        px_in, px_out = float(today[i_in]['close']), float(today[i_in]['close']) * 0.97
        cid_b, cid_s = '%s-b1' % p, '%s-x1' % p
        if k == 4:          # this one is a short (futures), on the coin's bars
            shorts += [{'time': (t_in - pd.Timedelta(minutes=5)).strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'entry_placed',
                        'product': p.replace('-USD', '-20DEC26-CDE'), 'spot': p, 'contracts': 3, 'trigger': px_in,
                        'stop': px_in * 1.02, 'target': px_in * 0.95},
                       {'time': t_in.strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'entry_filled', 'client_order_id': 's-' + p,
                        'product': p.replace('-USD', '-20DEC26-CDE'), 'contracts': 3, 'price': px_in, 'fee': 0.12},
                       {'time': t_out.strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'closed', 'how': 'stop',
                        'product': p.replace('-USD', '-20DEC26-CDE'), 'price': px_in * 1.025, 'pnl': -4.5, 'fee': 0.11}]
            continue
        led += [{'time': t_in.strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'entry_mode', 'product': p,
                 'mode': ['scale_in', 'full', 'bottom'][k % 3], 'levels': {'Stop_Exit': px_in * 0.985, 'Sell_Target_1': px_in * 1.03}},
                {'time': t_in.strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'gate_flag', 'product': p, 'gate': 'downtrend',
                 'mode': 'full', 'reason': 'downtrend: test'} if k == 1 else
                {'time': t_in.strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'refused', 'product': p, 'reason': 'x'},
                {'time': t_in.strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'placed', 'intent': {
                    'product': p, 'leg': 'b1', 'side': 'BUY', 'order_type': 'LIMIT', 'base_size': 5,
                    'client_order_id': cid_b, 'limit_price': px_in, 'stop_price': None, 'purpose': 'entry'}},
                {'time': (t_in + pd.Timedelta(seconds=40)).strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'status',
                 'client_order_id': cid_b, 'product': p, 'status': 'OPEN', 'filled_qty': 2, 'filled_price': px_in, 'fee': 0.1},
                {'time': (t_in + pd.Timedelta(minutes=2)).strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'status',
                 'client_order_id': cid_b, 'product': p, 'status': 'FILLED', 'filled_qty': 5, 'filled_price': px_in, 'fee': 0.2},
                {'time': t_out.strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'stop_moved', 'product': p, 'stop_price': px_in * 0.99},
                {'time': t_out.strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'placed', 'intent': {
                    'product': p, 'leg': 'fl' if k % 2 else 'st', 'side': 'SELL', 'order_type': 'MARKET', 'base_size': 5,
                    'client_order_id': cid_s, 'limit_price': None, 'stop_price': None, 'purpose': 'flatten' if k % 2 else 'exit'}},
                {'time': (t_out + pd.Timedelta(seconds=5)).strftime('%Y-%m-%dT%H:%M:%S'), 'event': 'status',
                 'client_order_id': cid_s, 'product': p, 'status': 'FILLED', 'filled_qty': 5, 'filled_price': px_out, 'fee': 0.2}]
        for j in range(4):
            tt = (t_in - pd.Timedelta(hours=2 * j + 1)).tz_convert('UTC')
            news[day].append({'id': '%s%d' % (p, j), 'source': 'testwire', 'kind': 'news',
                              'time': tt.strftime('%Y-%m-%dT%H:%M:%SZ'), 'title': '%s headline %d — test' % (p, j),
                              'url': 'https://example.com/%d' % j, 'products': [p] if j != 2 else [],
                              'tone': ['bullish', 'bearish', 'neutral', 'bullish'][j], 'weight': j - 1, 'tags': []})
    regime = [{'computed_at': '%sT00:10:00-05:00' % day, 'state': 'bear', 'computed_state': 'bear', 'drawdown_pct': 36.2,
               'last_date': day, 'last_close': 80000.0, 'fear_greed': 10, 'btc_dominance_pct': 58.1,
               'btc_funding_rate': -1.6e-05}]
    end = pd.Timestamp(day, tz=ET)
    scenario('real', day, {'virtual': led, 'virtual_futures': shorts}, bars, news, regime,
             nows=[(end + pd.Timedelta(hours=20), False), (end + pd.Timedelta(hours=25), False),
                   (end + pd.Timedelta(hours=26), False), (end + pd.Timedelta(hours=27), True)])
print('loss review parity: %d file checks equal, %d differ' % (same, bad))
sys.exit(1 if bad else 0)
