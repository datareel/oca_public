# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The 12/08 profit fixes and early signals (oca_prod 35d969a / 2f4aac5): settings, stop_on_close, the early reads."""
import datetime
import json
import os
import tempfile
import unittest

from oca_trader import early_signals as early
from oca_trader.settings import TradeConfigError, TradeSettings
from oca_trader.tests.test_virtual import VirtualTest

UTC = datetime.timezone.utc


class SettingsTest(unittest.TestCase):
    def load(self, d):
        with tempfile.NamedTemporaryFile('w', suffix='.json', delete=False) as f:
            json.dump(d, f)
        try:
            return TradeSettings.load(f.name)
        finally:
            os.unlink(f.name)

    def test_defaults_off(self):
        s = TradeSettings()
        self.assertEqual((s.single_entry, s.min_net_reward_risk, s.stop_on_close, s.ai_no_rules, s.ai_order_keep_min,
                          s.ai_shorts, s.chase_gate, s.flow_gate, s.btc_gate, s.unlock_gate),
                         (False, 0.0, False, False, 0, False, 'off', 'off', 'off', 'off'))
        self.assertEqual(s.stop_backstop_pct, 3.0)

    def test_keys_load_and_checks(self):
        s = self.load({'single_entry': True, 'ai_shorts': True, 'chase_gate': 'record', 'flow_window_min': 30})
        self.assertTrue(s.single_entry and s.ai_shorts)
        with self.assertRaises(TradeConfigError):
            self.load({'flow_gate': 'on'})
        with self.assertRaises(TradeConfigError):
            self.load({'flow_window_min': 4})
        with self.assertRaises(TradeConfigError):
            self.load({'unlock_days_before': -1})


class StopOnCloseTest(VirtualTest):
    def bracket(self, b, stop=99.0):
        b.state['positions']['SOL-USD'] = 5.0
        b.place({'product': 'SOL-USD', 'leg': 'x1', 'side': 'SELL', 'order_type': 'BRACKET', 'base_size': 5.0,
                 'client_order_id': 'x1', 'limit_price': 105.0, 'stop_price': stop, 'purpose': 'exit'})

    def test_wick_under_stop_holds_close_under_sells(self):
        b = self.broker(stop_on_close=True, virtual_cash=10002)
        self.run_bars(b, [])
        self.bracket(b)
        self.run_bars(b, [(100, 100, 98.5, 99.5, 1000)])            # a wick under 99, closed over it
        self.assertEqual(b.order('x1')['status'], 'OPEN')
        self.run_bars(b, [(100, 100, 98.5, 99.5, 1000), (99.5, 99.6, 98.6, 98.8, 1000)])
        self.assertEqual(b.order('x1')['status'], 'FILLED')
        self.assertEqual(b.order('x1')['filled_price'], 98.8)

    def test_backstop(self):
        b = self.broker(stop_on_close=True, stop_backstop_pct=3.0, virtual_cash=10003)
        self.run_bars(b, [])
        self.bracket(b)
        self.run_bars(b, [(100, 100, 95.0, 99.5, 1000)])             # under 99 x 0.97 = 96.03
        self.assertEqual(b.order('x1')['filled_price'], 99.0 * 0.97)

    def test_off_is_the_touch(self):
        b = self.broker(virtual_cash=10004)
        self.run_bars(b, [])
        self.bracket(b)
        self.run_bars(b, [(100, 100, 98.5, 99.5, 1000)])
        self.assertEqual(b.order('x1')['filled_price'], 99.0)


class EarlyReadsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.m = self.tmp.name
        self.now = int(datetime.datetime(2026, 12, 9, 17, 0, tzinfo=UTC).timestamp())

    def tearDown(self):
        self.tmp.cleanup()

    def put(self, kind, product, rows):
        d = os.path.join(self.m, kind, early.oca_day(self.now).isoformat())
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, product + '.jsonl'), 'w') as f:
            for r in rows:
                f.write(json.dumps(r) + '\n')

    def iso(self, t):
        return datetime.datetime.fromtimestamp(t, UTC).strftime('%Y-%m-%dT%H:%M:%S.000000Z')

    def test_flow(self):
        self.put('trades', 'SOL-USD', [{'time': self.iso(self.now - 600), 'buy_share': 0.7},
                                       {'time': self.iso(self.now - 1200), 'buy_share': 0.5},
                                       {'time': self.iso(self.now - 7200), 'buy_share': 0.0}])
        self.put('books', 'SOL-USD', [{'time': self.iso(self.now - 600), 'bid_depth_2pct_usd': 4.0, 'ask_depth_2pct_usd': 1.0},
                                      {'time': self.iso(self.now - 300), 'bid_depth_2pct_usd': 1.0, 'ask_depth_2pct_usd': 1.0}])
        f = early.flow(self.m, 'SOL-USD', self.now, 60)
        self.assertEqual((f.prints, f.books), (2, 2))
        self.assertAlmostEqual(f.buy_share, 0.6)
        self.assertAlmostEqual(f.book_ratio, 2.0)

    def test_btc_and_window_and_unlock(self):
        rows = [{'start': self.iso(self.now - (6 - k) * 3600).replace('.000000', ''), 'close': c}
                for k, c in enumerate([100, 100, 99, 98, 97, 95])]
        self.put('candles/ONE_HOUR', 'BTC-USD', rows)
        self.assertAlmostEqual(early.btc_change_4h(self.m, self.now), 95 / 100 - 1)
        self.assertTrue(early.in_et_window(self.now, '11:00', '13:00'))      # 12:00 ET
        self.assertTrue(early.in_et_window(self.now, '23:00', '12:30'))
        self.assertFalse(early.in_et_window(self.now, '04:00', '08:00'))
        u = os.path.join(self.m, 'unlocks.json')
        json.dump({'unlocks': [{'product': 'PUMP-USD', 'start': '2026-12-12', 'end': '2026-12-14', 'note': 'team'}]}, open(u, 'w'))
        self.assertEqual(early.unlock_near(u, 'PUMP-USD', self.now, 7), 'token unlock 2026-12-12 to 2026-12-14 (team)')
        self.assertEqual(early.unlock_near(u, 'PUMP-USD', self.now, 2), '')
        self.assertEqual(early.pct(-0.0312), '-3.1%')


if __name__ == '__main__':
    unittest.main()
