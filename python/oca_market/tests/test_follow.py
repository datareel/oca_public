# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import os
import tempfile
import time
import unittest
from unittest import mock

from oca_apis import records
from oca_common import clock
from oca_market import follow

UTC = datetime.timezone.utc


class Market:
    def __init__(self, empty_today=False):
        self.calls, self.empty_today = [], empty_today

    def products(self, quote, order=None):
        return [dict({k: None for k in records.PRODUCT}, product_id='BTC-USD', quote='USD',
                     timestamp_utc='2026-11-19T05:01:00Z')]

    def candles(self, pid, g, start, end, order=None):
        self.calls.append((pid, g, start, end))
        if self.empty_today and start >= clock.day_bounds(datetime.date(2026, 11, 19))[0] and g != 'ONE_DAY':
            raise RuntimeError('no data')
        out, t = [], start
        step = follow.BAR_SEC[g]
        while t < end:
            out.append({'product_id': pid, 'start': records.utc_iso(t), 'open': 1, 'high': 1, 'low': 1, 'close': 1,
                        'volume': 1, 'source': 'x'})
            t += datetime.timedelta(seconds=step)
        return out

    def book(self, pid, limit=250, order=None):
        return {'product_id': pid, 'time': '2026-11-19T05:01:00Z'}


class FollowTest(unittest.TestCase):
    def test_yesterday_rewritten_once_and_first_bar(self):
        with tempfile.TemporaryDirectory() as d:
            env = {'OCA_DATA': d}
            now = datetime.datetime(2026, 11, 19, 5, 1, tzinfo=UTC)           # 00:01 ET: the new day's first bar
            m = Market(empty_today=True)
            with mock.patch('oca_apis.providers.coinbase.Coinbase.futures', return_value=[]):
                s = follow.follow_once(m, env, now)
            self.assertEqual(s['failed'], [])                                  # no bar yet is not a failure
            self.assertEqual(s['yesterday'], 4)                                # BTC + ETH x 2 granularities
            y = os.path.join(d, 'var', 'oca_market', 'candles', 'FIVE_MINUTE', '2026-11-18', 'BTC-USD.jsonl')
            self.assertEqual(sum(1 for _ in open(y)), 288)
            with mock.patch('oca_apis.providers.coinbase.Coinbase.futures', return_value=[]):
                s = follow.follow_once(m, env, now)
            self.assertEqual(s['yesterday'], 0)                                # newer than the day's end: complete
            os.utime(y, (time.time(), clock.day_bounds(datetime.date(2026, 11, 18))[1].timestamp() - 60))
            with mock.patch('oca_apis.providers.coinbase.Coinbase.futures', return_value=[]):
                s = follow.follow_once(m, env, now)
            self.assertEqual(s['yesterday'], 1)                                # written before the day ended


if __name__ == '__main__':
    unittest.main()
