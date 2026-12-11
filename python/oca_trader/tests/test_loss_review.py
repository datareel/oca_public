# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import json
import os
import tempfile
import unittest
from pathlib import Path

import pandas as pd

from oca_trader import loss_review as LR

ET = 'America/New_York'


def bars(product, start='2026-11-17 00:00', n=288, p0=100.0, step=-0.05):
    t0 = pd.Timestamp(start, tz=ET).tz_convert('UTC')
    out = []
    for i in range(n):
        c = p0 + step * i
        out.append({'product_id': product, 'start': (t0 + pd.Timedelta(minutes=5 * i)).strftime('%Y-%m-%dT%H:%M:%SZ'),
                    'open': c + 0.02, 'high': c + 0.1, 'low': c - 0.1, 'close': c, 'volume': 10.0 + i % 7,
                    'source': 'test'})
    return out


def loader(product, gran, start, end):
    if gran == 'ONE_HOUR':
        return []
    rows = bars(product, p0=50000.0, step=-10.0) if product == 'BTC-USD' else bars(product)
    return [r for r in rows if start <= pd.Timestamp(r['start']) < end]


LEDGER = [
    {'time': '2026-11-17T00:01:00', 'event': 'start_of_day', 'cash': 10000},
    {'time': '2026-11-17T10:00:00', 'event': 'entry_mode', 'product': 'AAA-USD', 'mode': 'scale_in',
     'levels': {'Stop_Exit': 90.0, 'Sell_Target_1': 110.0}},
    {'time': '2026-11-17T10:00:00', 'event': 'placed', 'intent': {
        'product': 'AAA-USD', 'leg': 'b1', 'side': 'BUY', 'order_type': 'LIMIT', 'base_size': 10,
        'client_order_id': 'b1', 'limit_price': 94.0, 'stop_price': None, 'purpose': 'entry'}},
    {'time': '2026-11-17T10:05:00', 'event': 'status', 'client_order_id': 'b1', 'product': 'AAA-USD',
     'status': 'FILLED', 'filled_qty': 10, 'filled_price': 94.0, 'fee': 0.5},
    {'time': '2026-11-17T23:55:00', 'event': 'placed', 'intent': {
        'product': 'AAA-USD', 'leg': 'fl', 'side': 'SELL', 'order_type': 'MARKET', 'base_size': 10,
        'client_order_id': 'fl1', 'limit_price': None, 'stop_price': None, 'purpose': 'flatten'}},
    {'time': '2026-11-17T23:55:05', 'event': 'status', 'client_order_id': 'fl1', 'product': 'AAA-USD',
     'status': 'FILLED', 'filled_qty': 10, 'filled_price': 86.0, 'fee': 0.5},
]
SHORTS = [
    {'time': '2026-11-17T09:00:00', 'event': 'entry_placed', 'product': 'BBB-20DEC26-CDE', 'spot': 'BBB-USD',
     'contracts': 2, 'trigger': 95.0, 'stop': 97.0, 'target': 90.0},
    {'time': '2026-11-17T09:10:00', 'event': 'entry_filled', 'product': 'BBB-20DEC26-CDE', 'client_order_id': 's1',
     'contracts': 2, 'price': 95.0, 'fee': 0.1},
    {'time': '2026-11-17T11:00:00', 'event': 'closed', 'product': 'BBB-20DEC26-CDE', 'how': 'stop', 'price': 98.5,
     'pnl': -7.0, 'fee': 0.1},
    {'time': '2026-11-17T12:00:00', 'event': 'closed', 'product': 'CCC', 'how': 'target', 'price': 1, 'pnl': 3.0},
]


class LossReviewTest(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.trading = Path(self.d.name) / 'trading'
        for book, recs in (('virtual', LEDGER), ('virtual_futures', SHORTS)):
            p = self.trading / 'coinbase' / book
            p.mkdir(parents=True)
            (p / '2026-11-17.jsonl').write_text(''.join(json.dumps(r) + '\n' for r in recs))
        self.env = {'OCA_DATA': self.d.name}

    def tearDown(self):
        self.d.cleanup()

    def run_review(self, now, force=False):
        return LR.review('2026-11-17', 'virtual', env=self.env, bars=loader, now=now, force=force,
                         trading=self.trading)

    def test_both_books_fills_technicals_causes(self):
        recs = self.run_review(pd.Timestamp('2026-11-18 01:00', tz=ET))
        self.assertEqual(sorted(r['book'] for r in recs), ['long', 'virtual_futures'])
        lg = next(r for r in recs if r['book'] == 'long')
        self.assertEqual((lg['product'], lg['avg_entry'], lg['avg_exit'], lg['entry_time']),
                         ('AAA-USD', 94.0, 86.0, '10:05:00'))
        self.assertEqual([f['leg'] for f in lg['entries'] + lg['exits']], ['b1', 'fl'])
        self.assertIn('vwap', lg['tech_entry'])
        self.assertIsNotNone(lg['tech_entry']['rsi14_5m'])
        self.assertLess(lg['btc_move_pct'], -1)
        joined = ' | '.join(lg['causes'])
        self.assertIn('BTC moved', joined)
        self.assertIn('slipped through the stop', joined)           # 86 under the 90 stop
        self.assertIn('never reached Target 1', joined)
        self.assertTrue(lg['final'])
        sh = next(r for r in recs if r['book'] == 'virtual_futures')
        self.assertEqual((sh['product'], sh['side'], sh['net']), ('BBB-USD', 'short', -7.0))
        self.assertIn('slipped through the stop', ' | '.join(sh['causes']))   # 98.5 over the 97 stop
        md = (self.trading / 'coinbase' / 'virtual' / 'losses' / '2026-11-17.md').read_text()
        self.assertIn('INTERNAL ONLY', md)
        self.assertIn('AAA-USD long', md)

    def test_news_from_the_enriched_store(self):
        d = Path(self.d.name) / 'var' / 'oca_news'
        d.mkdir(parents=True)
        items = [{'time': '2026-11-17T14:30:00Z', 'source': 'cd', 'title': 'AAA listed', 'products': ['AAA-USD'],
                  'tone': 'positive', 'weight': 2, 'tags': [], 'coins': []},
                 {'time': '2026-11-17T14:40:00Z', 'source': 'cd', 'title': 'other coin', 'products': ['ZZZ-USD'],
                  'tone': 'negative', 'weight': 1, 'tags': []}]
        (d / '2026-11-17.jsonl').write_text(''.join(json.dumps(i) + '\n' for i in items))
        got = LR.news_for('AAA-USD', pd.Timestamp('2026-11-17 00:00', tz=ET), pd.Timestamp('2026-11-17 23:00', tz=ET),
                          self.env)
        self.assertEqual(got, [{'time': '11-17 09:30', 'source': 'cd', 'title': 'AAA listed', 'tone': 'positive',
                                'weight': 2}])
        self.run_review(pd.Timestamp('2026-11-18 01:00', tz=ET))
        md = (self.trading / 'coinbase' / 'virtual' / 'losses' / '2026-11-17.md').read_text()
        self.assertIn('  - 11-17 09:30 cd: AAA listed (positive 2)', md)

    def test_fall_back_hour(self):
        self.assertEqual(str(LR._et('2026-11-01T01:30:00')), '2026-11-01 01:30:00-04:00')
        self.assertEqual(str(LR._et('2026-03-08T02:30:00')), '2026-03-08 03:00:00-04:00')

    def test_final_losses_are_not_rewritten(self):
        self.run_review(pd.Timestamp('2026-11-18 01:00', tz=ET))
        path = self.trading / 'coinbase' / 'virtual' / 'losses' / '2026-11-17.jsonl'
        n = len(path.read_text().splitlines())
        self.run_review(pd.Timestamp('2026-11-18 02:00', tz=ET))
        self.assertEqual(len(path.read_text().splitlines()), n)
        self.run_review(pd.Timestamp('2026-11-18 02:00', tz=ET), force=True)
        self.assertEqual(len(path.read_text().splitlines()), n + 1)
        self.assertEqual(len(LR.load_records(path)), 1)               # the newer line replaces the older

    def test_not_final_inside_the_window(self):
        recs = self.run_review(pd.Timestamp('2026-11-17 12:00', tz=ET))
        sh = next(r for r in recs if r['book'] == 'virtual_futures')
        self.assertFalse(sh['final'])

    def test_candles_and_causes_words(self):
        idx = pd.DatetimeIndex([pd.Timestamp('2026-11-17 10:00', tz=ET), pd.Timestamp('2026-11-17 10:05', tz=ET)])
        df = pd.DataFrame({'Open': [10, 10.6], 'High': [11, 10.6], 'Low': [9.9, 9.0], 'Close': [10.6, 9.1],
                           'Volume': [1, 1]}, index=idx)
        names = [p['name'] for p in LR.candles_at(df, pd.Timestamp('2026-11-17 10:10', tz=ET))]
        self.assertIn('bearish engulfing', names)
        self.assertEqual(LR.causes({'side': 'long', 'exits': [], 'events': []}), ['stop hit (no rule matched)'])
        c = LR.causes({'side': 'long', 'exits': [], 'events': [], 'weekend': True, 'regime': {'state': 'bear'},
                       'tech_entry': {'price': 9, 'vwap': 10, 'ema20_5m': 10, 'psar_trend_5m': 'down'}})
        self.assertEqual([x.split(' (')[0] for x in c], ['weekend', 'bear market regime'])   # at the fill: not a cause
        c = LR.causes({'side': 'long', 'exits': [], 'events': [],
                       'tech_decision': {'price': 9, 'vwap': 10, 'ema20_5m': 10, 'psar_trend_5m': 'down'}})
        self.assertEqual([x.split(' (')[0] for x in c], ['decided in a downtrend'])


if __name__ == '__main__':
    unittest.main()
