# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The TAM / FAM hold trader (hold_trader.py): a plan's holding followed on the model's own virtual account (buys when
the plan buys, sells when it sells, everything when it closes), idempotent runs, small moves wait, the kill switch
holds buys. oca_prod's C++ twin is replayed by its automate/tests/hold_trader_parity.py."""

import datetime
import json
import tempfile
import unittest
from pathlib import Path

import pandas as pd

from oca_trader.hold_trader import HoldTrader
from oca_trader.risk import KillSwitch
from oca_trader.settings import TradePaths, TradeSettings

TZ = 'America/New_York'


class Clock:
    def __init__(self):
        self.now = datetime.datetime(2026, 11, 20, 10, 0)

    def __call__(self):
        return self.now


def bars(price):
    idx = pd.date_range(pd.Timestamp('2026-11-20 09:00', tz=TZ), periods=12, freq='5min')
    return pd.DataFrame([(price, price, price, price, 1e6)] * 12, columns=['Open', 'High', 'Low', 'Close', 'Volume'], index=idx)


class HoldTraderTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.paths = TradePaths(self.root)
        self.clock = Clock()
        self.price = {'SOL-USD': 100.0}
        self.kill = KillSwitch(self.paths.kill_file, env={})
        (self.root / 'screeners' / 'fam' / 'reports').mkdir(parents=True)

    def tearDown(self):
        self.tmp.cleanup()

    def plans(self, held, status='OPEN'):
        p = {'id': 'fam-SOL-USD-1', 'product': 'SOL-USD', 'issued_price': 100.0, 'status': status, 'held': held}
        book = {'active': {'SOL-USD': p} if status in ('OPEN', 'WAITING') else {},
                'closed': [] if status in ('OPEN', 'WAITING') else [p], 'cooldown': {}}
        (self.root / 'screeners' / 'fam' / 'reports' / 'fam_plans.json').write_text(json.dumps(book))

    def run_once(self):
        s = TradeSettings(slippage_pct=0.0, virtual_spread_pct=0.0)
        t = HoldTrader('fam', s, self.paths, self.clock, lambda p: bars(self.price[p]), self.kill)
        return t, t.run()

    def book(self):
        return json.loads((self.root / 'trading' / 'coinbase' / 'virtual_fam' / 'hold_book.json').read_text())['fam-SOL-USD-1']

    def ai_plan(self, dollars, stop=None, target=None):
        """An AI policy core's plan (oca_cores/agent.py write_hold_plans, 11/27): its own dollars, stop and target."""
        p = {'id': 'fam-SOL-USD-1', 'product': 'SOL-USD', 'status': 'OPEN', 'held': 1.0, 'ai_dollars': dollars,
             'stop': stop, 'target': target, 'plan_time': 'x'}
        (self.root / 'screeners' / 'fam' / 'reports' / 'fam_plans.json').write_text(
            json.dumps({'active': {p['id']: p}, 'closed': []}))

    def test_ai_plan_dollars_stop_and_no_buy_again(self):
        self.ai_plan(2000.0)
        self.price['SOL-USD'] = 80.0
        self.run_once()
        b = self.book()
        self.assertEqual((b['full'], b['held'], b['ai_dollars']), (25.0, 25.0, 2000.0))
        self.ai_plan(1000.0)                           # resized: half the dollars at the price now
        self.run_once()
        self.assertEqual(self.book()['held'], 12.5)
        self.ai_plan(1000.0, stop=75.0, target=120.0)
        self.price['SOL-USD'] = 74.0                   # at or under the AI's stop: sold, not bought again
        _, out = self.run_once()
        b = self.book()
        self.assertEqual(b['held'], 0.0)
        self.assertEqual(b['exit_reason'], "at or under the AI's stop 75")
        self.price['SOL-USD'] = 90.0
        _, out = self.run_once()
        self.assertEqual(self.book()['held'], 0.0)
        self.assertNotIn('buy', out)

    def test_follow_the_plan(self):
        self.plans(0.5)
        t, out = self.run_once()
        b = self.book()
        self.assertEqual((b['full'], b['held']), (25.0, 12.5))
        self.assertAlmostEqual(t.broker.cash(), 25000 - 1250 - 1250 * 0.006, places=2)
        _, out = self.run_once()                       # nothing new: no order
        self.assertNotIn('buy', out)
        self.plans(1.0)                                # the adds filled
        self.run_once()
        self.assertEqual(self.book()['held'], 25.0)
        self.price['SOL-USD'] = 120.0
        self.plans(0.75)                               # a sell point sold a quarter
        self.run_once()
        self.assertAlmostEqual(self.book()['held'], 18.75)
        self.plans(0.75, status='CLOSED')              # the plan closed: everything goes
        self.run_once()
        b = self.book()
        self.assertEqual(b['held'], 0.0)
        self.assertTrue(b['closed'])

    def test_small_moves_wait_and_kill_holds_buys(self):
        self.plans(0.002)                              # $5: under min_order_dollars
        _, out = self.run_once()
        self.assertEqual(self.book()['held'], 0.0)
        self.kill.trip('test', self.clock.now)
        self.plans(0.5)
        self.run_once()
        self.assertEqual(self.book()['held'], 0.0)


if __name__ == '__main__':
    unittest.main()
