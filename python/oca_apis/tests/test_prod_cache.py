# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import json
import os
import tempfile
import unittest
from unittest import mock

from oca_apis import records
from oca_apis.providers import prod_cache, registry

UTC = datetime.timezone.utc
NOW = datetime.datetime(2026, 11, 18, 17, 0, tzinfo=UTC)


class ProdCacheTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        m = os.path.join(self.tmp.name, 'var', 'oca_market')
        os.makedirs(os.path.join(m, 'products'))
        os.makedirs(os.path.join(m, 'candles', 'ONE_HOUR', '2026-11-18'))
        os.makedirs(os.path.join(m, 'books', '2026-11-18'))
        with open(os.path.join(m, 'products', '2026-11-18.jsonl'), 'w') as f:
            for ts, price in (('2026-11-18T16:00:00Z', 1.0), ('2026-11-18T16:45:00Z', 2.0)):
                f.write(json.dumps(dict({k: None for k in records.PRODUCT}, product_id='X-USD', quote='USD',
                                        price=price, timestamp_utc=ts, source='coinbase')) + '\n')
        with open(os.path.join(m, 'candles', 'ONE_HOUR', '2026-11-18', 'X-USD.jsonl'), 'w') as f:
            for h in (14, 15, 16):
                f.write(json.dumps({'product_id': 'X-USD', 'start': '2026-11-18T%02d:00:00Z' % h, 'open': 1, 'high': 2,
                                    'low': 0.5, 'close': 1.5, 'volume': 3, 'source': 'coinbase'}) + '\n')
        with open(os.path.join(m, 'books', '2026-11-18', 'X-USD.jsonl'), 'w') as f:
            f.write(json.dumps({'product_id': 'X-USD', 'spread_pct': 0.1}) + '\n')
        self.p = prod_cache.ProdCache(self.tmp.name, now=lambda: NOW)

    def tearDown(self):
        self.tmp.cleanup()

    def test_reads(self):
        self.assertEqual([r['price'] for r in self.p.products()], [2.0])                # the newest snapshot
        c = self.p.candles('X-USD', 'ONE_HOUR', datetime.datetime(2026, 11, 18, 15, tzinfo=UTC), NOW)
        self.assertEqual([r['start'][11:13] for r in c], ['15', '16'])
        self.assertEqual(c[0]['source'], 'prod_cache')
        self.assertEqual(self.p.book('X-USD')['spread_pct'], 0.1)

    def test_registry_read_only_never_calls_a_vendor(self):
        os.makedirs(os.path.join(self.tmp.name, 'flags'))
        open(os.path.join(self.tmp.name, 'flags', 'primary_download'), 'w').write('oca_prod\n')
        with mock.patch.dict('os.environ', {'OCA_DATA': self.tmp.name}):
            md = registry.MarketData()
            md._providers['prod_cache'] = self.p
            self.assertTrue(md.read_only)
            rows = md.products('USD', order=['coinbase'])                          # the caller's order is ignored
            self.assertEqual(rows[0]['source'], 'prod_cache')


if __name__ == '__main__':
    unittest.main()
