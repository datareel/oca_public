# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import os
import tempfile
import unittest

from oca_apis import records
from oca_market import bars

UTC = datetime.timezone.utc


class FakeMarket:
    """Hourly made-up bars for any range; counts the calls."""

    def __init__(self):
        self.calls = []

    def candles(self, product_id, granularity, start, end):
        self.calls.append((start, end))
        out, t = [], start
        while t < end:
            out.append(records.ordered({'product_id': product_id, 'start': records.utc_iso(t), 'open': 1.0,
                                        'high': 2.0, 'low': 0.5, 'close': 1.5, 'volume': 10.0, 'source': 'fake'},
                                       records.CANDLE))
            t += datetime.timedelta(hours=1)
        return out


class BarStoreTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.env = {'OCA_DATA': self.tmp.name}
        self.now = datetime.datetime(2026, 11, 18, 17, 0, tzinfo=UTC)   # 12:00 ET

    def tearDown(self):
        self.tmp.cleanup()

    def test_past_days_cached_today_fetched(self):
        m = FakeMarket()
        store = bars.BarStore(m, env=self.env, now=lambda: self.now)
        start = datetime.datetime(2026, 11, 16, 5, 0, tzinfo=UTC)       # 11/16 00:00 ET
        rows = store.candles('BTC-USD', 'ONE_HOUR', start, self.now)
        self.assertEqual(len(rows), 24 + 24 + 12)
        self.assertEqual(rows[0]['start'], '2026-11-16T05:00:00Z')
        self.assertEqual(list(rows[0]), records.CANDLE)
        self.assertEqual(len(m.calls), 1)        # three missing days next to each other: one fetch
        self.assertTrue(os.path.exists(store.day_file('BTC-USD', 'ONE_HOUR', datetime.date(2026, 11, 16))))
        self.assertFalse(os.path.exists(store.day_file('BTC-USD', 'ONE_HOUR', datetime.date(2026, 11, 18))))
        again = store.candles('BTC-USD', 'ONE_HOUR', start, self.now)
        self.assertEqual(again, rows)
        self.assertEqual(len(m.calls), 2)   # only today again

    def test_range_inside_one_day(self):
        store = bars.BarStore(FakeMarket(), env=self.env, now=lambda: self.now)
        s = datetime.datetime(2026, 11, 17, 10, 0, tzinfo=UTC)
        rows = store.candles('ETH-USD', 'ONE_HOUR', s, s + datetime.timedelta(hours=3))
        self.assertEqual([r['start'][11:13] for r in rows], ['10', '11', '12'])

    def test_books(self):
        store = bars.BarStore(FakeMarket(), env=self.env, now=lambda: self.now)
        book = {'product_id': 'BTC-USD', 'time': '2026-11-18T17:00:01.5Z', 'best_bid': 99.0, 'best_ask': 101.0,
                'mid': 100.0, 'spread_pct': 2.0, 'source': 'fake'}
        store.save_book(book)
        store.save_book(book)
        got = store.books('BTC-USD', datetime.date(2026, 11, 18))
        self.assertEqual(len(got), 2)
        self.assertEqual(list(got[0]), records.BOOK)

    def test_products(self):
        store = bars.BarStore(FakeMarket(), env=self.env, now=lambda: self.now)
        row = {k: None for k in records.PRODUCT}
        row.update(product_id='BTC-USD', price=1.0, timestamp_utc='2026-11-19T04:30:00Z')   # 23:30 ET 11/18
        path = store.save_products([row, dict(row, product_id='ETH-USD')])
        self.assertTrue(path.endswith('products/2026-11-18.jsonl'))
        got = store.products(datetime.date(2026, 11, 18))
        self.assertEqual([r['product_id'] for r in got], ['BTC-USD', 'ETH-USD'])
        self.assertEqual(list(got[0]), records.PRODUCT)
        self.assertIsNone(store.save_products([]))

    def test_to_frame(self):
        df = bars.to_frame(FakeMarket().candles('BTC-USD', 'ONE_HOUR', self.now, self.now +
                                                datetime.timedelta(hours=2)))
        self.assertEqual(len(df), 2)
        self.assertEqual(str(df['start'].dt.tz), 'UTC')


if __name__ == '__main__':
    unittest.main()
