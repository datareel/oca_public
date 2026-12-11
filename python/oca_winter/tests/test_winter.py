# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""oca_winter: the winter book and the AI shorts on a made-up data root."""
import datetime
import json
import os
import tempfile
import unittest

from oca_winter import winter as W

UTC = datetime.timezone.utc
T0 = int(datetime.datetime(2026, 12, 9, 17, 0, tzinfo=UTC).timestamp())


def _w(path, rows):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'a') as f:
        for r in rows:
            f.write(json.dumps(r) + '\n')


def _iso(t):
    return datetime.datetime.fromtimestamp(t, UTC).strftime('%Y-%m-%dT%H:%M:%SZ')


def _day(t):
    return W.oca_day(t).isoformat()


class WinterTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = self.tmp.name
        self.var = os.path.join(self.root, 'var', 'oca_market')
        for t in range(T0 - 96 * 3600, T0 + 4 * 3600, 3600):
            _w(os.path.join(self.var, 'futures', _day(t) + '.jsonl'),
               [{'timestamp_utc': _iso(t), 'root': r, 'perpetual': True, 'funding_rate': 0.00001} for r in ('ETH', 'BTC')])

    def tearDown(self):
        self.tmp.cleanup()

    def bars(self, product, kind, start, end, step, f):
        for t in range(start, end, step):
            o, c = f(t), f(t + step)
            _w(os.path.join(self.var, 'candles', kind, _day(t), product + '.jsonl'),
               [{'start': _iso(t), 'open': o, 'high': max(o, c) * 1.001, 'low': min(o, c) * 0.999, 'close': c}])

    def run_cycle(self, now, settings=None, ai=None):
        s = W.Settings(**(settings or {}))
        book = W.Book(os.path.join(self.root, 'trading', 'coinbase', 'virtual_winter'))
        book.load(s.start_cash)
        out = W.cycle(s, book, os.path.join(self.var, 'candles'), os.path.join(self.var, 'futures'), now,
                      ai or W.AiPlan())
        return out, book.acct

    def test_trend_short_opens_then_stops(self):
        falling = lambda t: 3000.0 * (1 - 0.004 * (t - (T0 - 120 * 3600)) / 3600)
        self.bars('ETH-USD', 'ONE_HOUR', T0 - 120 * 3600, T0, 3600, falling)
        self.bars('ETH-USD', 'FIVE_MINUTE', T0 - 3600, T0 + 2 * 3600, 300,
                  lambda t: falling(T0) * (1 + (0.08 if t >= T0 + 3600 else 0)))
        out, acct = self.run_cycle(T0 + 600, {'flush_long': False})
        self.assertIn('1 opened', out)
        self.assertEqual(acct['positions']['ETH-USD']['setup'], 'trend_short')
        out, acct = self.run_cycle(T0 + 2 * 3600, {'flush_long': False})
        self.assertIn('1 closed', out)
        self.assertEqual(acct['trades'], 1)
        self.assertLess(acct['realized'], 0)

    def ai(self, **kw):
        a = W.AiPlan(on=True, plan_time='2026-12-09T12:05:00', plan_t=T0 + 300)
        for k, v in kw.items():
            setattr(a, k, v)
        return a

    def test_ai_short_fills_at_sell_then_target(self):
        px = lambda t: 100.0 if t < T0 + 1800 else 106.0 if t < T0 + 3600 else 90.0
        self.bars('BTC-USD', 'FIVE_MINUTE', T0 - 3600, T0 + 3 * 3600, 300, px)
        short = {'product': 'BTC-USD', 'side': 'short', 'sell': 105.0, 'stop': 120.0, 'target': 95.0, 'dollars': 1000.0}
        no_perp = {'product': 'NOPE-USD', 'side': 'short', 'sell': 1.0, 'stop': 2.0, 'target': 0.5}
        out, acct = self.run_cycle(T0 + 2400, {'trend_short': False, 'flush_long': False}, self.ai(shorts=[short, no_perp]))
        p = acct['positions']['BTC-USD']
        self.assertEqual((p['setup'], p['entry'], p['margin']), ('ai_short', 105.0, 1000.0))
        self.assertNotIn('NOPE-USD', acct['positions'])
        out, acct = self.run_cycle(T0 + 3 * 3600, {'trend_short': False, 'flush_long': False}, self.ai(shorts=[short]))
        self.assertEqual(acct['trades'], 1)
        self.assertGreater(acct['realized'], 0)
        out, acct = self.run_cycle(T0 + 3 * 3600 + 300, {'trend_short': False, 'flush_long': False}, self.ai(shorts=[short]))
        self.assertNotIn('BTC-USD', acct['positions'])     # the same plan does not open it again

    def test_ai_cover_kill_and_off(self):
        self.bars('BTC-USD', 'FIVE_MINUTE', T0 - 3600, T0 + 3 * 3600, 300, lambda t: 100.0)
        short = {'product': 'BTC-USD', 'side': 'short', 'sell': 99.0, 'stop': 120.0, 'target': 80.0}
        cfg = {'trend_short': False, 'flush_long': False}
        out, acct = self.run_cycle(T0 + 1200, cfg, self.ai(shorts=[short], killed=True))
        self.assertEqual(acct['positions'], {})
        out, acct = self.run_cycle(T0 + 1200, cfg, self.ai(shorts=[short], on=False))
        self.assertEqual(acct['positions'], {})
        out, acct = self.run_cycle(T0 + 1200, cfg, self.ai(shorts=[short]))
        self.assertIn('BTC-USD', acct['positions'])
        later = self.ai(covers={'BTC-USD'}, plan_time='2026-12-09T12:40:00', plan_t=T0 + 2400)
        out, acct = self.run_cycle(T0 + 3000, cfg, later)
        self.assertEqual(acct['positions'], {})
        log = open(os.path.join(self.root, 'trading', 'coinbase', 'virtual_winter', _day(T0) + '.jsonl')).read()
        self.assertIn('"how":"cover"', log)


if __name__ == '__main__':
    unittest.main()
