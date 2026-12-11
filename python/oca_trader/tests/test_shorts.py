# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Phase 10: futures facts, the short plans, the virtual futures broker and the short trader (made-up data)."""

import datetime
import tempfile
import unittest
from pathlib import Path

import pandas as pd

from oca_trader import futures as FX
from oca_trader import shorts
from oca_trader.settings import TradePaths, TradeSettings
from oca_trader.virtual import BrokerError
from oca_trader.virtual_futures import VirtualFuturesBroker

TZ = 'America/New_York'
PERP = {'product_id': 'SLP-20DEC30-CDE', 'root': 'SOL', 'contract_size': 5.0, 'expiry': '2089-12-30T16:00:00Z',
        'perpetual': True, 'funding_rate': 0.0001, 'funding_interval_s': 3600.0, 'overnight_short_margin': 0.2,
        'intraday_short_margin': 0.1, 'open_interest': 1000.0, 'price': 100.0, 'price_increment': 0.01,
        'base_min_size': 1.0, 'session_open': True, 'trading_disabled': False, 'cancel_only': False}
DATED = dict(PERP, product_id='SOL-27NOV26-CDE', expiry='2026-11-27T16:00:00Z', perpetual=False, open_interest=5000.0)
SOON = dict(DATED, product_id='SOL-20NOV26-CDE', expiry='2026-11-20T16:00:00Z', open_interest=9e9)
NEUTRAL = dict(virtual_through_pct=0.0, virtual_touch_fill_prob=1.0, virtual_participation_pct=1e9,
               virtual_fast_range_atr=1e9, virtual_spread_pct=0.0, slippage_pct=0.0, futures_fee_pct=0.0)


class Clock:
    def __init__(self, t):
        self.now = t

    def __call__(self):
        return self.now


def frame(rows, start='2026-11-18 09:00'):
    idx = pd.date_range(pd.Timestamp(start, tz=TZ), periods=len(rows), freq='5min')
    return pd.DataFrame(rows, columns=['Open', 'High', 'Low', 'Close', 'Volume'], index=idx)


FLAT = (100, 100.2, 99.8, 100, 1000)


class FuturesMathTest(unittest.TestCase):
    def test_contract_choice(self):
        now = datetime.datetime(2026, 11, 18, tzinfo=datetime.timezone.utc)
        self.assertEqual(FX.contract_for('SOL-USD', [DATED, PERP, SOON], now)['product_id'], PERP['product_id'])
        self.assertEqual(FX.contract_for('SOL-USD', [DATED, SOON], now)['product_id'], DATED['product_id'])
        self.assertIsNone(FX.contract_for('SOL-USD', [SOON], now))
        self.assertIsNone(FX.contract_for('PEPE-USD', [PERP], now))

    def test_margin_liquidation_funding(self):
        self.assertEqual(FX.contracts(1050, 100, PERP), 2)
        self.assertAlmostEqual(FX.margin(2, 100, PERP), 200.0)                       # overnight 20%
        self.assertAlmostEqual(FX.liquidation(100, PERP), 116.0)                     # +20% x 0.8
        self.assertTrue(FX.stop_ok(100, 105, PERP))
        self.assertFalse(FX.stop_ok(100, 110, PERP))                                 # past half way to 116
        self.assertAlmostEqual(FX.funding(2, 100, PERP, 3), -0.3)                    # a short earns 0.01%/h
        self.assertEqual(FX.funding(2, 100, DATED, 3), 0.0)


class PlansTest(unittest.TestCase):
    def test_plans(self):
        cand = [{'Product': 'SOL-USD', 'Action': 'SHORT WATCH', 'Side': 'Short', 'CIP_Score': 60, 'Entry': 98.0,
                 'Stop': 101.0, 'Target_1': 95.0, 'Close': 100.0},
                {'Product': 'SOL-USD', 'Action': 'LONG WATCH', 'Side': 'Long', 'CIP_Score': 90},
                {'Product': 'PEPE-USD', 'Action': 'SHORT WATCH', 'Side': 'Short', 'CIP_Score': 70, 'Entry': 1,
                 'Stop': 1.1, 'Target_1': 0.9, 'Close': 1},
                {'Product': 'SOL-USD', 'Action': 'SHORT WATCH', 'Side': 'Short', 'CIP_Score': 60, 'Entry': 98.0,
                 'Stop': 112.0, 'Target_1': 95.0, 'Close': 100.0}]
        p, refused = shorts.plans(cand, [PERP], TradeSettings(short_risk_per_trade=100, short_max_margin=3000))
        self.assertEqual(len(p), 1)
        self.assertEqual((p[0]['product'], p[0]['trigger'], p[0]['stop'], p[0]['target']),
                         (PERP['product_id'], 98.0, 101.0, 95.0))
        self.assertEqual(p[0]['contracts'], 6)          # 100 / ((101-98) x 5 + fees) -> 6
        whys = dict(refused)
        self.assertIn('no Coinbase futures', whys['PEPE-USD'])
        self.assertIn('liquidation', whys['SOL-USD'])


class BrokerTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.clock = Clock(datetime.datetime(2026, 11, 18, 9, 30))

    def tearDown(self):
        self.tmp.cleanup()

    def broker(self, **kw):
        s = TradeSettings(**{**NEUTRAL, **kw})
        return VirtualFuturesBroker(Path(self.tmp.name) / ('a%d.json' % len(kw)), s, self.clock, [PERP])

    def go(self, b, rows, until):
        b.update({PERP['product_id']: frame([FLAT] * 6 + rows)})
        self.clock.now = datetime.datetime(2026, 11, 18, *until)
        b.update({PERP['product_id']: frame([FLAT] * 6 + rows)})

    def test_short_then_target(self):
        b = self.broker()
        b.update({PERP['product_id']: frame([FLAT] * 6)})
        b.place({'client_order_id': 'e-se', 'product': PERP['product_id'], 'kind': 'SELL_STOP', 'contracts': 2,
                 'trigger': 99.0, 'stop': 103.0, 'target': 96.0})
        self.go(b, [(100, 100, 98.5, 99, 1000)], (9, 40))
        self.assertEqual(b.order('e-se')['status'], 'FILLED')
        self.assertEqual(b.positions()[PERP['product_id']]['contracts'], -2)
        self.assertAlmostEqual(b.margin_used(), 2 * 5 * 99 * 0.2)
        b.place({'client_order_id': 'e-bx', 'product': PERP['product_id'], 'kind': 'BUY_BRACKET', 'contracts': 2,
                 'stop': 103.0, 'target': 96.0})
        self.go(b, [(100, 100, 98.5, 99, 1000), (99, 99.2, 98.8, 99, 1000), (99, 99, 95.5, 96, 1000)], (9, 50))
        self.assertEqual(b.order('e-bx')['status'], 'FILLED')
        self.assertAlmostEqual(b.state['cash'], 10000 + (99 - 96) * 2 * 5)
        self.assertEqual(b.positions(), {})

    def test_stop_first_and_liquidation(self):
        b = self.broker()
        b.update({PERP['product_id']: frame([FLAT] * 6)})
        b.place({'client_order_id': 'e-se', 'product': PERP['product_id'], 'kind': 'SELL_STOP', 'contracts': 1,
                 'trigger': 99.0, 'stop': 103.0, 'target': 96.0})
        self.go(b, [(100, 100, 98.5, 99, 1000)], (9, 40))
        # no exit order: a spike to the liquidation estimate (99 x 1.16) closes it
        self.go(b, [(100, 100, 98.5, 99, 1000), (99, 116, 99, 115, 1000)], (9, 50))
        liq = [o for o in b.state['orders'].values() if o['status'] == 'LIQUIDATED']
        self.assertEqual(len(liq), 1)
        self.assertAlmostEqual(liq[0]['avg'], 99 * 1.16)
        self.assertEqual(b.positions(), {})

    def test_rejects(self):
        b = self.broker()
        with self.assertRaises(BrokerError) as cm:
            b.place({'client_order_id': 'x', 'product': PERP['product_id'], 'kind': 'SELL_STOP', 'contracts': 200,
                     'trigger': 99.0, 'stop': 103.0, 'target': 96.0})
        self.assertEqual(cm.exception.code, 'INSUFFICIENT_MARGIN')
        with self.assertRaises(BrokerError) as cm:
            b.place({'client_order_id': 'y', 'product': PERP['product_id'], 'kind': 'SELL_STOP', 'contracts': 1,
                     'trigger': 99.0, 'stop': 112.0, 'target': 96.0})
        self.assertEqual(cm.exception.code, 'STOP_BEYOND_LIQUIDATION')
        with self.assertRaises(BrokerError) as cm:
            b.place({'client_order_id': 'z', 'product': PERP['product_id'], 'kind': 'SELL_STOP', 'contracts': 1,
                     'trigger': 99.005, 'stop': 103.0, 'target': 96.0})
        self.assertEqual(cm.exception.code, 'INVALID_PRICE_PRECISION')

    def test_funding_accrues_hourly(self):
        b = self.broker()
        b.update({PERP['product_id']: frame([FLAT] * 6)})
        b.place({'client_order_id': 'e-se', 'product': PERP['product_id'], 'kind': 'SELL_STOP', 'contracts': 2,
                 'trigger': 99.0, 'stop': 103.0, 'target': 90.0})
        self.go(b, [(100, 100, 98.5, 99, 1000)], (9, 40))
        cash = b.state['cash']
        rows = [(100, 100, 98.5, 99, 1000)] + [(99, 99.5, 98.8, 99, 1000)] * 40
        self.go(b, rows, (12, 45))                     # three full hours after the fill
        self.assertGreater(b.state['cash'], cash)      # a positive rate pays the short


class TraderTest(unittest.TestCase):
    def test_cycle_entry_exit_flatten(self):
        with tempfile.TemporaryDirectory() as d:
            tp = TradePaths(Path(d))
            s = TradeSettings(**NEUTRAL, short_min_score=50)
            clock = Clock(datetime.datetime(2026, 11, 18, 9, 30))
            broker = VirtualFuturesBroker(tp.root / 'coinbase' / 'virtual_futures' / 'account.json', s, clock, [PERP])
            rows = [FLAT] * 6
            loader = lambda p: frame(rows)     # noqa: E731
            cand = [{'Product': 'SOL-USD', 'Action': 'SHORT WATCH', 'Side': 'Short', 'CIP_Score': 60, 'Entry': 99.0,
                     'Stop': 102.0, 'Target_1': 96.0, 'Close': 100.0}]
            t = shorts.ShortTrader(s, tp, broker, clock, loader)
            self.assertIn('short entries: SOL-USD', t.cycle(cand, [PERP]))
            rows.append((100, 100, 98.5, 99, 1000))
            clock.now = datetime.datetime(2026, 11, 18, 9, 40)
            t = shorts.ShortTrader(s, tp, broker, clock, loader)
            t.cycle(cand, [PERP])
            self.assertTrue(any(r['event'] == 'exit_placed' for r in t.records()))
            self.assertIn('no new shorts', shorts.ShortTrader(s, tp, broker, clock, loader).cycle(cand, [PERP]))
            clock.now = datetime.datetime(2026, 11, 18, 23, 55)
            out = shorts.ShortTrader(s, tp, broker, clock, loader).cycle(cand, [PERP])
            self.assertTrue(out.startswith('flatten: SLP-20DEC30-CDE'))
            self.assertEqual(broker.positions(), {})
            self.assertFalse([o for o in broker.state['orders'].values() if o['status'] == 'OPEN'])

    def _gap_fill(self, **kw):
        # the bar opens at 95, through the 99 trigger and under the 96 target: the entry fills at 95
        with tempfile.TemporaryDirectory() as d:
            tp = TradePaths(Path(d))
            s = TradeSettings(**NEUTRAL, short_min_score=50, **kw)
            clock = Clock(datetime.datetime(2026, 11, 18, 9, 30))
            broker = VirtualFuturesBroker(tp.root / 'coinbase' / 'virtual_futures' / 'account.json', s, clock, [PERP])
            rows = [FLAT] * 6
            loader = lambda p: frame(rows)     # noqa: E731
            cand = [{'Product': 'SOL-USD', 'Action': 'SHORT WATCH', 'Side': 'Short', 'CIP_Score': 60, 'Entry': 99.0,
                     'Stop': 102.0, 'Target_1': 96.0, 'Close': 100.0}]
            shorts.ShortTrader(s, tp, broker, clock, loader).cycle(cand, [PERP])
            rows.append((95, 95.2, 94.8, 95, 1000))
            clock.now = datetime.datetime(2026, 11, 18, 9, 40)
            t = shorts.ShortTrader(s, tp, broker, clock, loader)
            t.cycle(cand, [PERP])
            filled = [r for r in t.records() if r['event'] == 'entry_filled']
            placed = [r for r in t.records() if r['event'] == 'exit_placed']
            return filled[0]['price'], placed[0]['stop'], placed[0]['target']

    def test_exit_reanchored_on_a_gap_fill(self):
        self.assertEqual(self._gap_fill(), (95.0, 102.0, 96.0))                            # off: the plan's levels
        self.assertEqual(self._gap_fill(short_reanchor_exit=True), (95.0, 98.0, 92.0))     # moved by the 4 gap

    def test_cooldown_after_a_stop(self):
        def run(days):
            with tempfile.TemporaryDirectory() as d:
                tp = TradePaths(Path(d))
                s = TradeSettings(**NEUTRAL, short_min_score=50, short_cooldown_days=days)
                clock = Clock(datetime.datetime(2026, 11, 18, 9, 30))
                book = tp.root / 'coinbase' / 'virtual_futures'
                book.mkdir(parents=True)
                (book / '2026-11-17.jsonl').write_text(
                    '{"time": "2026-11-17T10:00:00", "event": "closed", "product": "SLP-20DEC30-CDE", "how": "stop", '
                    '"price": 102.0, "pnl": -90.0, "fee": 0.0}\n')
                broker = VirtualFuturesBroker(book / 'account.json', s, clock, [PERP])
                cand = [{'Product': 'SOL-USD', 'Action': 'SHORT WATCH', 'Side': 'Short', 'CIP_Score': 60,
                         'Entry': 99.0, 'Stop': 102.0, 'Target_1': 96.0, 'Close': 100.0}]
                t = shorts.ShortTrader(s, tp, broker, clock, lambda p: frame([FLAT] * 6))
                return t.cycle(cand, [PERP]), t.records()
        out, _ = run(0)
        self.assertIn('short entries: SOL-USD', out)
        out, recs = run(1)
        self.assertIn('no new shorts', out)
        self.assertTrue(any('short cooldown' in r.get('why', '') for r in recs if r['event'] == 'refused'))


if __name__ == '__main__':
    unittest.main()


class FuturesFeedsTest(unittest.TestCase):
    def test_learn_and_journal_from_a_shorts_day(self):
        import json as _json
        from oca_db import jsonl
        from oca_db.feeds import journal, learn
        with tempfile.TemporaryDirectory() as d:
            tp = TradePaths(Path(d))
            s = TradeSettings(**NEUTRAL, short_min_score=50)
            clock = Clock(datetime.datetime(2026, 11, 18, 9, 30))
            broker = VirtualFuturesBroker(tp.root / 'coinbase' / 'virtual_futures' / 'account.json', s, clock, [PERP])
            rows = [FLAT] * 6
            loader = lambda p: frame(rows)     # noqa: E731
            cand = [{'Product': 'SOL-USD', 'Action': 'SHORT WATCH', 'Side': 'Short', 'CIP_Score': 60, 'Entry': 99.0,
                     'Stop': 102.0, 'Target_1': 96.0, 'Close': 100.0},
                    {'Product': 'DOGE-USD', 'Action': 'SHORT WATCH', 'Side': 'Short', 'CIP_Score': 60, 'Entry': 1,
                     'Stop': 1.1, 'Target_1': 0.9, 'Close': 1}]
            shorts.ShortTrader(s, tp, broker, clock, loader).cycle(cand, [PERP])
            rows.append((100, 100, 98.5, 99, 1000))
            clock.now = datetime.datetime(2026, 11, 18, 9, 40)
            shorts.ShortTrader(s, tp, broker, clock, loader).cycle(cand, [PERP])
            rows.append((99, 99.2, 98.8, 99, 1000))
            rows.append((99, 99, 95.5, 96, 1000))
            clock.now = datetime.datetime(2026, 11, 18, 9, 55)
            shorts.ShortTrader(s, tp, broker, clock, loader).cycle(cand, [PERP])
            ledger = tp.root / 'coinbase' / 'virtual_futures' / '2026-11-18.jsonl'
            env = {'OCA_DATA': d}
            path, n = learn.feed_futures_day(ledger, env=env)
            counts = jsonl.check(path)
            self.assertEqual((counts['Trade'], counts['Fill'], counts['Lesson']), (1, 2, 1))
            trade = next(r for r in jsonl.read(path) if r['class'] == 'Trade')
            self.assertEqual((trade['result'], trade['exits']), ('Win', 'target'))
            recs = [_json.loads(x) for x in open(ledger)]
            objs = journal.objects(datetime.date(2026, 11, 18), recs, [], mode='virtual_futures')
            ref = [o for o in objs if o['class'] == 'Refusal']
            self.assertEqual([r['product_id'] for r in ref], ['DOGE-USD'])
