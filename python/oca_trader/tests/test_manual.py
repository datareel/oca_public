# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Manual tickets (manual.py): accept / refuse, buy ladders, exits for what fills, changes, cancels, sells only of
manual coins, the kill switch, the watched stop, day tickets, and the CIP trader keeping out of a manual coin."""

import datetime
import json
import tempfile
import unittest
from pathlib import Path

import pandas as pd

from oca_trader import manual
from oca_trader.risk import KillSwitch
from oca_trader.settings import TradePaths, TradeSettings
from oca_trader.virtual import VirtualBroker

TZ = 'America/New_York'
NEUTRAL = dict(virtual_through_pct=0.0, virtual_touch_fill_prob=1.0, virtual_participation_pct=1e9,
               virtual_fast_range_atr=1e9, virtual_max_spread_pct=1e9, virtual_spread_pct=0.0,
               virtual_min_bar_volume_usd=0.0, virtual_gap_minutes=10 ** 6, virtual_weekend_liquidity_factor=1.0,
               slippage_pct=0.0, virtual_cash=10000.0)
PRODUCT = {'product_id': 'SOL-USD', 'status': 'online', 'base_increment': 0.001, 'quote_increment': 0.01,
           'base_min_size': 0.01, 'volume_24h': 1e9}


class Market:
    """A clock and the 5 minute bars up to it: each step adds one bar (open, high, low, close)."""

    def __init__(self):
        self.now = datetime.datetime(2026, 10, 21, 9, 30)
        self.rows = [(100, 100.1, 99.9, 100, 1000)] * 6

    def __call__(self):
        return self.now

    def step(self, o, h, low, c):
        self.rows.append((o, h, low, c, 1000))
        self.now += datetime.timedelta(minutes=5)

    def bars(self, product):
        idx = pd.date_range(pd.Timestamp('2026-10-21 09:00', tz=TZ), periods=len(self.rows), freq='5min')
        return pd.DataFrame(self.rows, columns=['Open', 'High', 'Low', 'Close', 'Volume'], index=idx)


class ManualTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.paths = TradePaths(self.root)
        self.paths.create('virtual')
        self.m = Market()
        self.settings = TradeSettings(**NEUTRAL)
        self.broker = VirtualBroker(self.paths.account_file('virtual'), self.settings, self.m)
        self.broker.set_products([PRODUCT])
        self.kill = KillSwitch(self.paths.kill_file, env={})
        self.n = 0

    def tearDown(self):
        self.tmp.cleanup()

    def mt(self):
        return manual.ManualTrader('virtual', self.settings, self.paths, self.broker, self.m, self.m.bars, self.kill)

    def ticket(self, side='BUY', tranches=((99, 5),), stop=None, targets=(), order_type='LIMIT', duration='gtc', **kw):
        self.n += 1
        tid = 'm261021093%03d%04x' % (self.n, self.n)
        doc = {'id': tid, 'created': '2026-10-21T09:30:00', 'actor': 'test', 'product': 'SOL-USD', 'side': side,
               'order_type': order_type, 'tranches': [{'price': p, 'size': s} for p, s in tranches], 'stop': stop,
               'targets': [{'price': p, 'size': s} for p, s in targets], 'duration': duration, 'note': '', **kw}
        d = self.paths.mode_dir('virtual') / 'manual' / 'tickets'
        d.mkdir(parents=True, exist_ok=True)
        (d / (tid + '.json')).write_text(json.dumps(doc))
        return tid

    def events(self, mt, ev):
        return [r for r in mt.ledger.records if r['event'] == ev]

    def status(self, mt, tid):
        return mt.tickets()[tid]['status']

    def test_refused_ticket(self):
        tid = self.ticket(tranches=((99, 5),), stop=100)        # a stop over the buy
        mt = self.mt()
        mt.work()
        self.assertEqual(self.status(mt, tid), 'refused')
        self.assertIn('the stop must be under every buy price', self.events(mt, 'ticket')[0]['reason'])
        self.assertEqual(manual.problems({'id': 'x', 'product': 'sol', 'side': 'HOLD'}, manual.plan_of({}))[:3],
                         ["bad ticket id 'x'", "product 'sol' is not a Coinbase product id like BTC-USD",
                          "side 'HOLD' is not BUY or SELL"])

    def test_buy_ladder_exits_and_done(self):
        tid = self.ticket(tranches=((99, 5), (97, 5)), stop=95, targets=((102, 4), (105, 6)))
        mt = self.mt()
        mt.work()
        placed = self.events(mt, 'placed')
        self.assertEqual([p['intent']['client_order_id'] for p in placed],
                         [manual.cid(tid, 'b1', 1), manual.cid(tid, 'b2', 1)])
        self.m.step(100, 100, 98.5, 98.6)                       # b1 fills
        mt = self.mt()
        mt.work()
        st = mt.ledger.state()
        self.assertAlmostEqual(st.held()['SOL-USD'].qty, 5)
        exits = [o for o in st.open_orders() if o['purpose'] == 'exit']
        self.assertEqual([(o['leg'], o['order_type'], o['base_size'], o['limit_price'], o['stop_price']) for o in exits],
                         [('x1', 'BRACKET', 4.0, 102.0, 95.0), ('x2', 'BRACKET', 1.0, 105.0, 95.0)])
        self.m.step(98.6, 98.6, 96.5, 96.8)                     # b2 fills: the exits are placed again for 10
        mt = self.mt()
        mt.work()
        exits = [o for o in mt.ledger.state().open_orders() if o['purpose'] == 'exit']
        self.assertEqual([(o['leg'], o['base_size']) for o in exits], [('x1', 4.0), ('x2', 6.0)])
        self.assertTrue(all(o['client_order_id'].endswith('x2') for o in exits))
        self.m.step(96.8, 105.5, 96.8, 105.2)                   # both targets
        mt = self.mt()
        mt.work()
        self.assertEqual(self.status(mt, tid), 'done')
        self.assertEqual(mt.ledger.state().held(), {})
        status = json.loads((self.paths.mode_dir('virtual') / 'manual' / 'status.json').read_text())
        self.assertEqual(status['tickets'][0]['status'], 'done')
        self.assertEqual(status['tickets'][0]['bought'], 10.0)

    def test_change_and_cancel(self):
        tid = self.ticket(tranches=((90, 5), (88, 5)))
        mt = self.mt()
        mt.work()
        d = self.paths.mode_dir('virtual') / 'manual' / 'tickets'
        (d / (tid + '.change.1.json')).write_text(json.dumps({'order_type': 'LIMIT', 'tranches': [
            {'price': 95, 'size': 6}, {'price': 93, 'size': 4}]}))
        mt = self.mt()
        mt.work()
        st = mt.ledger.state()
        self.assertEqual(sorted(o['client_order_id'] for o in st.open_orders()),
                         sorted([manual.cid(tid, 'b1', 2), manual.cid(tid, 'b2', 2)]))
        self.assertEqual(st.orders[manual.cid(tid, 'b1', 1)]['status'], 'CANCELLED')
        self.assertEqual(self.events(mt, 'changed')[0]['version'], 2)
        mt.work()                                                # the request is done once
        self.assertEqual(len(self.events(mt, 'changed')), 1)
        (d / (tid + '.cancel')).write_text('')
        mt = self.mt()
        mt.work()
        self.assertEqual(self.status(mt, tid), 'cancelled')
        self.assertEqual(mt.ledger.state().open_orders(), [])

    def test_change_after_a_fill_is_for_the_rest(self):
        tid = self.ticket(tranches=((99, 5), (97, 5)))
        mt = self.mt()
        mt.work()
        self.m.step(100, 100, 98.5, 98.6)                       # b1 fills (5)
        mt = self.mt()
        mt.work()
        d = self.paths.mode_dir('virtual') / 'manual' / 'tickets'
        (d / (tid + '.change.1.json')).write_text(json.dumps({'tranches': [{'price': 98, 'size': 5},
                                                                            {'price': 96, 'size': 5}]}))
        mt = self.mt()
        mt.work()
        open_ = mt.ledger.state().open_orders()
        self.assertEqual([(o['leg'], o['base_size'], o['limit_price']) for o in open_], [('b2', 5.0, 96.0)])

    def test_sell_only_manual_coins(self):
        self.broker.state['positions']['SOL-USD'] = 50.0      # someone else's coins in the account
        self.broker.save()
        tid = self.ticket(side='SELL', tranches=((101, 5),))
        mt = self.mt()
        mt.work()
        rej = self.events(mt, 'rejected')
        self.assertEqual(rej[0]['code'], 'NOT_MANUAL_COINS')
        self.assertEqual(self.status(mt, tid), 'refused')      # nothing it may sell: refused, the reason in the ledger
        buy = self.ticket(tranches=((99, 5),))
        self.m.step(100, 100, 98.5, 98.6)
        mt = self.mt()
        mt.work()
        self.m.step(98.6, 98.7, 98.5, 98.6)
        mt = self.mt()
        mt.work()
        self.assertEqual(self.status(mt, buy), 'done')
        sell = self.ticket(side='SELL', tranches=((101, 3),))
        mt = self.mt()
        mt.work()
        self.assertEqual([o['leg'] for o in mt.ledger.state().open_orders()], ['s1'])
        self.m.step(98.6, 98.7, 98.5, 98.6)                    # the bar the sell was placed in
        self.m.step(98.6, 101.5, 98.6, 101.2)
        self.m.step(101.2, 101.3, 101.1, 101.2)                # the virtual broker fills on closed bars
        mt = self.mt()
        mt.work()
        self.assertEqual(self.status(mt, sell), 'done')
        self.assertAlmostEqual(mt.ledger.state().held()['SOL-USD'].qty, 2)

    def test_kill_switch_holds_buys(self):
        self.kill.trip('test', self.m.now)
        tid = self.ticket()
        mt = self.mt()
        mt.work()
        mt.work()
        self.assertEqual(len(self.events(mt, 'held_by_kill')), 1)
        self.assertEqual(self.events(mt, 'placed'), [])
        self.assertEqual(self.status(mt, tid), 'active')
        self.kill.clear()
        mt = self.mt()
        mt.work()
        self.assertEqual(len(self.events(mt, 'placed')), 1)

    def test_watched_stop(self):
        tid = self.ticket(tranches=((99, 5),), stop=96)
        mt = self.mt()
        mt.work()
        self.m.step(100, 100, 98.5, 98.6)
        mt = self.mt()
        mt.work()
        self.assertEqual(mt.ledger.state().open_orders(), [])  # a stop alone rests nowhere
        self.m.step(98.6, 98.6, 95.5, 95.6)                    # at or under the stop: a market sell
        mt = self.mt()
        mt.work()
        self.assertEqual(len(self.events(mt, 'stopped')), 1)
        self.assertEqual(mt.ledger.state().held(), {})
        self.assertEqual(self.status(mt, tid), 'done')

    def test_day_ticket_ends(self):
        tid = self.ticket(tranches=((90, 5),), duration='day')
        mt = self.mt()
        mt.work()
        self.m.now = datetime.datetime(2026, 10, 22, 0, 5)
        mt = self.mt()
        mt.work()
        self.assertEqual(self.status(mt, tid), 'ended')
        self.assertEqual(mt.ledger.state().open_orders(), [])

    def test_products_in_use_and_trader_refusal(self):
        self.ticket(tranches=((90, 5),))
        self.assertEqual(self.mt().products_in_use(), {'SOL-USD'})
        from oca_trader.trader import Trader
        tr = Trader('virtual', self.settings, self.paths, self.broker, self.root / 'none.csv', bars_loader=self.m.bars,
                    clock=self.m, kill=self.kill)
        self.assertIn('SOL-USD', tr.manual.products_in_use())


if __name__ == '__main__':
    unittest.main()
