# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The realistic fill model of the virtual broker: each condition on its own, with every other one neutral."""

import datetime
import tempfile
import unittest
from pathlib import Path

import pandas as pd

from oca_trader.settings import TradeSettings
from oca_trader.virtual import BrokerError, VirtualBroker, draw

TZ = 'America/New_York'
NEUTRAL = dict(virtual_through_pct=0.0, virtual_touch_fill_prob=1.0, virtual_participation_pct=1e9,
               virtual_fast_range_atr=1e9, virtual_max_spread_pct=1e9, virtual_spread_pct=0.0,
               virtual_min_bar_volume_usd=0.0, virtual_gap_minutes=10 ** 6, virtual_weekend_liquidity_factor=1.0,
               slippage_pct=0.0)
PRODUCT = {'product_id': 'SOL-USD', 'status': 'online', 'base_increment': 0.001, 'quote_increment': 0.01,
           'base_min_size': 0.01, 'volume_24h': 100000.0}


class Clock:
    def __init__(self, t):
        self.now = t

    def __call__(self):
        return self.now


def frame(rows, start='2026-10-21 09:00', freq='5min', index=None):
    """(open, high, low, close, volume) bars, US Eastern."""
    idx = index if index is not None else pd.date_range(pd.Timestamp(start, tz=TZ), periods=len(rows), freq=freq)
    return pd.DataFrame(rows, columns=['Open', 'High', 'Low', 'Close', 'Volume'], index=idx)


FLAT = (100, 100.1, 99.9, 100, 1000)


class VirtualTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.clock = Clock(datetime.datetime(2026, 10, 21, 9, 30))

    def tearDown(self):
        self.tmp.cleanup()

    def broker(self, **kw):
        b = VirtualBroker(Path(self.tmp.name) / ('a%d.json' % len(kw)), TradeSettings(**{**NEUTRAL, **kw}),
                          self.clock)
        return b

    def buy(self, b, cid='b1', size=10.0, limit=99.0, product='SOL-USD'):
        return b.place({'product': product, 'leg': 'b1', 'side': 'BUY', 'order_type': 'LIMIT', 'base_size': size,
                        'client_order_id': cid, 'limit_price': limit, 'stop_price': None, 'purpose': 'entry'})

    def run_bars(self, b, after, until='10:30'):
        """Six flat bars before 09:30 (placement), then `after` from 09:30, clock moved to `until`."""
        rows = [FLAT] * 6 + list(after)
        b.update({'SOL-USD': frame(rows)})
        if not after:            # the first call: last prices at the placing time, the clock stays
            return
        hh, mm = (int(x) for x in until.split(':'))
        self.clock.now = datetime.datetime(2026, 10, 21, hh, mm)
        b.update({'SOL-USD': frame(rows)})

    # ---- each condition ----

    def test_limit_needs_trade_through(self):
        b = self.broker(virtual_through_pct=0.1, virtual_touch_fill_prob=0.0)
        self.run_bars(b, [])
        self.buy(b)
        self.run_bars(b, [(100, 100, 99.0, 99.5, 1000)])            # only touches 99.00
        self.assertEqual(b.order('b1')['status'], 'OPEN')
        self.run_bars(b, [(100, 100, 99.0, 99.5, 1000), (99.5, 99.5, 98.8, 99, 1000)])   # 98.80 < 99 x 0.999
        self.assertEqual(b.order('b1')['status'], 'FILLED')
        self.assertEqual(b.order('b1')['filled_price'], 99.0)

    def test_touch_fills_by_a_repeatable_draw(self):
        cids = ['c%d' % i for i in range(40)]
        b = self.broker(virtual_through_pct=0.1, virtual_touch_fill_prob=0.5)
        self.run_bars(b, [])
        for c in cids:
            self.buy(b, cid=c, size=0.1)
        bar_time = pd.Timestamp('2026-10-21 09:30', tz=TZ).tz_convert('UTC').tz_localize(None)
        self.run_bars(b, [(100, 100, 99.0, 99.5, 1e6)])
        filled = {c for c in cids if b.order(c)['status'] == 'FILLED'}
        expected = {c for c in cids if draw(c, bar_time) < 0.5}
        self.assertEqual(filled, expected)
        self.assertTrue(0 < len(filled) < len(cids))

    def test_participation_cap_gives_partial_fills(self):
        b = self.broker(virtual_participation_pct=10.0, virtual_cash=20000.0)
        self.run_bars(b, [])
        self.buy(b, size=150.0)
        self.run_bars(b, [(100, 100, 98, 99, 1000)])                  # 10% of 1000 = 100
        d = b.order('b1')
        self.assertEqual((d['status'], d['filled_qty']), ('OPEN', 100.0))
        self.assertEqual(b.positions(), {'SOL-USD': 100.0})
        self.run_bars(b, [(100, 100, 98, 99, 1000), (99, 99, 98, 98.5, 1000)])
        d = b.order('b1')
        self.assertEqual((d['status'], d['filled_qty']), ('FILLED', 150.0))

    def test_partial_fills_stay_on_the_size_increment(self):
        b = self.broker(virtual_participation_pct=0.3333, virtual_cash=20000.0)
        b.set_products([PRODUCT])
        self.run_bars(b, [])
        self.buy(b, size=10.0)
        self.run_bars(b, [(100, 100, 98, 99, 1000)])                  # 3.333 of 1000
        self.assertEqual(b.order('b1')['filled_qty'], 3.333)

    def test_low_volume_bar_fills_nothing(self):
        b = self.broker(virtual_min_bar_volume_usd=5000)
        self.run_bars(b, [])
        self.buy(b)
        self.run_bars(b, [(100, 100, 98, 99, 10)])                    # $990 of volume
        self.assertEqual(b.order('b1')['status'], 'OPEN')

    def test_wide_spread_blocks_limits(self):
        b = self.broker(virtual_max_spread_pct=0.5)
        b.set_book({'product_id': 'SOL-USD', 'spread_pct': 0.8})
        self.run_bars(b, [])
        self.buy(b)
        self.run_bars(b, [(100, 100, 98, 99, 1000)])
        self.assertEqual(b.order('b1')['status'], 'OPEN')
        b.set_book({'product_id': 'SOL-USD', 'spread_pct': 0.1})
        self.run_bars(b, [(100, 100, 98, 99, 1000), (99, 99.5, 98, 99, 1000)])
        self.assertEqual(b.order('b1')['status'], 'FILLED')

    def test_fast_market_blocks_entries_and_stops_fill_at_the_low(self):
        b = self.broker(virtual_fast_range_atr=4.0)
        self.run_bars(b, [])
        self.buy(b)
        self.run_bars(b, [(100, 100, 90, 92, 1000)])                  # range 10 vs ATR 0.2: a flash move
        self.assertEqual(b.order('b1')['status'], 'OPEN')
        self.clock.now = datetime.datetime(2026, 10, 21, 9, 30)
        b2 = self.broker(virtual_fast_range_atr=4.0, virtual_cash=10001)
        self.run_bars(b2, [])
        b2.state['positions']['SOL-USD'] = 10.0
        b2.place({'product': 'SOL-USD', 'leg': 'x1', 'side': 'SELL', 'order_type': 'BRACKET', 'base_size': 10.0,
                  'client_order_id': 'x1', 'limit_price': 105.0, 'stop_price': 97.0, 'purpose': 'exit'})
        self.run_bars(b2, [(100, 100, 90, 92, 1000)])
        self.assertEqual(b2.order('x1')['filled_price'], 90.0)

    def test_gap_through_a_buy_limit_does_not_fill(self):
        b = self.broker()
        self.run_bars(b, [])
        self.buy(b, limit=99.5)
        self.run_bars(b, [(99.0, 99.2, 98.8, 99.0, 1000)])            # prior close 100, opens under 99.5
        self.assertEqual(b.order('b1')['status'], 'OPEN')

    def test_outage_gap_and_reopen(self):
        b = self.broker(virtual_gap_minutes=15)
        idx = pd.DatetimeIndex([pd.Timestamp('2026-10-21 09:00', tz=TZ) + pd.Timedelta(minutes=5 * i)
                                for i in range(6)] + [pd.Timestamp('2026-10-21 09:45', tz=TZ),
                                                      pd.Timestamp('2026-10-21 09:50', tz=TZ)])
        rows = [FLAT] * 6 + [(98, 98.5, 97, 98, 1000), (98, 98.5, 97.5, 98, 1000)]
        b.update({'SOL-USD': frame(rows[:6], index=idx[:6])})
        self.buy(b, limit=98.0)
        b.state['positions']['SOL-USD'] = 5.0
        b.place({'product': 'SOL-USD', 'leg': 'x1', 'side': 'SELL', 'order_type': 'BRACKET', 'base_size': 5.0,
                 'client_order_id': 'x1', 'limit_price': 105.0, 'stop_price': 99.0, 'purpose': 'exit'})
        self.clock.now = datetime.datetime(2026, 10, 21, 9, 52)
        b.update({'SOL-USD': frame(rows[:7], index=idx[:7])})
        self.assertEqual(b.order('b1')['status'], 'OPEN')             # the reopen bar: no limit fill
        self.assertEqual(b.order('x1')['filled_price'], 98.0)         # the stop fills at the reopen price
        self.clock.now = datetime.datetime(2026, 10, 21, 9, 57)
        b.update({'SOL-USD': frame(rows, index=idx)})
        self.assertEqual(b.order('b1')['status'], 'FILLED')

    def test_product_status_blocks_fills_and_orders(self):
        b = self.broker()
        b.set_products([PRODUCT])
        self.run_bars(b, [])
        self.buy(b)
        b.set_products([dict(PRODUCT, cancel_only=True)])
        self.run_bars(b, [(100, 100, 98, 99, 1000)])
        self.assertEqual(b.order('b1')['status'], 'OPEN')
        with self.assertRaises(BrokerError) as cm:
            self.buy(b, cid='b2')
        self.assertEqual((cm.exception.code, cm.exception.error_class), ('CANCEL_ONLY', 'reject'))
        self.assertEqual(b.product_problem('SOL-USD'), 'cancel only')

    def test_weekend_halves_participation(self):
        self.clock.now = datetime.datetime(2026, 10, 24, 9, 30)      # Saturday
        b = self.broker(virtual_participation_pct=10.0, virtual_weekend_liquidity_factor=0.5, virtual_cash=20000.0)
        rows = [FLAT] * 6
        b.update({'SOL-USD': frame(rows, start='2026-10-24 09:00')})
        self.buy(b, size=150.0)
        self.clock.now = datetime.datetime(2026, 10, 24, 10, 0)
        b.update({'SOL-USD': frame(rows + [(100, 100, 98, 99, 1000)], start='2026-10-24 09:00')})
        self.assertEqual(b.order('b1')['filled_qty'], 50.0)

    def test_stop_pays_half_spread_and_slippage(self):
        b = self.broker(virtual_spread_pct=0.2, slippage_pct=0.05)
        b.state['positions']['SOL-USD'] = 1.0
        self.run_bars(b, [])
        b.place({'product': 'SOL-USD', 'leg': 'x1', 'side': 'SELL', 'order_type': 'BRACKET', 'base_size': 1.0,
                 'client_order_id': 'x1', 'limit_price': 105.0, 'stop_price': 99.5, 'purpose': 'exit'})
        self.run_bars(b, [(100, 100, 99.0, 99.2, 1000)])
        self.assertAlmostEqual(b.order('x1')['filled_price'], 99.5 * (1 - 0.001 - 0.0005))

    # ---- placement rejects ----

    def test_coinbase_rejects(self):
        b = self.broker()
        b.set_products([PRODUCT])
        self.run_bars(b, [])
        cases = [(dict(size=0.005), 'BELOW_MIN_SIZE'), (dict(size=1.0005), 'INVALID_SIZE_PRECISION'),
                 (dict(limit=99.005), 'INVALID_PRICE_PRECISION'), (dict(limit=106.0), 'INVALID_LIMIT_PRICE'),
                 (dict(size=2000.0), 'ORDER_TOO_LARGE'), (dict(size=200.0, limit=99.0), 'INSUFFICIENT_FUND')]
        for i, (kw, code) in enumerate(cases):
            with self.subTest(code=code):
                with self.assertRaises(BrokerError) as cm:
                    self.buy(b, cid='r%d' % i, **kw)
                self.assertEqual((cm.exception.code, cm.exception.error_class), (code, 'reject'))
        with self.assertRaises(BrokerError) as cm:
            b.place({'product': 'SOL-USD', 'leg': 'x1', 'side': 'SELL', 'order_type': 'BRACKET', 'base_size': 1.0,
                     'client_order_id': 'x9', 'limit_price': 105.0, 'stop_price': 97.0, 'purpose': 'exit'})
        self.assertEqual(cm.exception.code, 'INSUFFICIENT_FUND')

    def test_normalize_and_steps_follow_the_product(self):
        from oca_trader.planner import OrderIntent
        import dataclasses
        b = self.broker()
        b.set_products([PRODUCT])
        fields = {f.name for f in dataclasses.fields(OrderIntent)}
        base = dict(product='SOL-USD', leg='b1', side='BUY', order_type='LIMIT', base_size=1.23456,
                    client_order_id='n1', limit_price=99.019, stop_price=None, purpose='entry')
        intent = b.normalize(OrderIntent(**{k: v for k, v in base.items() if k in fields}))
        self.assertEqual((intent.base_size, intent.limit_price), (1.234, 99.01))
        self.assertEqual(b.size_step('SOL-USD', 99), 0.001)
        self.assertEqual(b.round_price('SOL-USD', 101.234, 'sell'), 101.24)

    def test_api_failures_are_repeatable(self):
        b = self.broker(virtual_api_fail_pct=50.0)
        self.run_bars(b, [])
        seen = {}
        for i in range(30):
            cid = 'f%d' % i
            try:
                self.buy(b, cid=cid, size=0.1)
                seen[cid] = 'ok'
            except BrokerError as e:
                seen[cid] = (e.error_class, e.unknown)
                if e.unknown:
                    self.assertIsNotNone(b.order(cid))    # placed: the trader's sync finds it
                else:
                    self.assertIsNone(b.order(cid))       # rate limited: never placed
        kinds = set(seen.values())
        self.assertIn('ok', kinds)
        self.assertIn(('rate', False), kinds)
        self.assertIn(('infra', True), kinds)
        b2 = self.broker(virtual_api_fail_pct=50.0, virtual_cash=10000.5)
        again = {}
        for cid in seen:
            try:
                b2.place({'product': 'SOL-USD', 'leg': 'b1', 'side': 'BUY', 'order_type': 'LIMIT', 'base_size': 0.1,
                          'client_order_id': cid, 'limit_price': 99.0, 'stop_price': None, 'purpose': 'entry'})
                again[cid] = 'ok'
            except BrokerError as e:
                again[cid] = (e.error_class, e.unknown)
        self.assertEqual(again, seen)


if __name__ == '__main__':
    unittest.main()
