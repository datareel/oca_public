# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import json
import os
import tempfile
import unittest

from oca_market import regime as R

UTC = datetime.timezone.utc


def series(closes, start='2025-01-01'):
    d0 = datetime.date.fromisoformat(start)
    return [{'d': (d0 + datetime.timedelta(days=i)).isoformat(), 'c': c} for i, c in enumerate(closes)]


class RegimeTest(unittest.TestCase):
    def test_states_and_since(self):
        up = [100.0 + i for i in range(300)]
        self.assertEqual(R.compute(series(up))['state'], 'bull')
        r = R.compute(series(up + [399 * 0.75] * 10))                     # 25% under the high
        self.assertEqual((r['state'], r['high_close']), ('correction', 399.0))
        self.assertEqual(r['since'], series(up + [0] * 10)[300]['d'])
        r = R.compute(series(up + [399 * 0.6]))
        self.assertEqual(r['state'], 'bear')
        self.assertEqual(r['cross'], 'golden')

    def test_winter_and_sticky_bear(self):
        up = [20000.0 + 80 * i for i in range(1000)]                       # a cycle high of 99920
        down = [99920.0 * (1 - 0.0021 * k) for k in range(1, 260)]          # 54% under it, SMA 200 falling
        r = R.compute(series(up + down))
        self.assertEqual(r['state'], 'winter')
        self.assertGreater(r['cycle_drawdown_pct'], 50)
        self.assertLess(r['sma200_change_30d'], 0)
        self.assertIn('a crypto winter', R.narrative(r))
        flat = R.compute(series(up + down + [down[-1]] * 400))               # one-year high ages out, under SMA 200
        self.assertEqual(flat['state'], 'bear')                              # sticky: not back to bull or correction
        rec = R.compute(series(up + down + [down[-1]] * 400 + [down[-1] * (1 + 0.004 * k) for k in range(1, 200)]))
        self.assertEqual(rec['state'], 'bull')                               # over a rising SMA 200: out of the bear
        self.assertEqual(R.compute(series(up + down), R.load_config({'next_halving': '2028-04-15'}))['days_to_halving'],
                         (datetime.date(2028, 4, 15) - datetime.date.fromisoformat(series(up + down)[-1]['d'])).days)
        for bad in ({'winter_drawdown_pct': 0}, {'winter_bear_days': 0}, {'cycle_days': 100},
                    {'next_halving': '2028-13-01'}, {'next_halving': '2028-W15-1'}):
            with self.assertRaises(ValueError):
                R.load_config(bad)
        self.assertEqual(R.load_config({'override': 'winter'})['override'], 'winter')

    def test_cmc_backup(self):
        calls = []

        def get(url, headers=None):
            calls.append(url)
            return {'data': {'value': 8, 'value_classification': 'Extreme fear'}} if 'fear' in url else \
                {'data': {'btc_dominance': 58.484340914}}
        out = R.cmc_backup({'fear_greed': None, 'fear_greed_label': '', 'btc_dominance_pct': None}, 'k', get)
        self.assertEqual(out, {'fear_greed': 8, 'fear_greed_label': 'Extreme Fear', 'btc_dominance_pct': 58.4843})
        full = {'fear_greed': 11, 'fear_greed_label': 'Extreme Fear', 'btc_dominance_pct': 57.9}
        self.assertEqual(R.cmc_backup(dict(full), 'k', get), full)            # nothing missing: no call
        self.assertEqual(len(calls), 2)
        self.assertEqual(R.cmc_backup({'fear_greed': None, 'btc_dominance_pct': None}, '', get),
                         {'fear_greed': None, 'btc_dominance_pct': None})      # no key: nothing

    def test_override_and_config(self):
        cfg = R.load_config({'override': 'bear', 'correction_drawdown_pct': 10})
        r = R.compute(series([100.0] * 60), cfg)
        self.assertEqual((r['state'], r['computed_state']), ('bear', 'bull'))
        self.assertIn('set by hand', R.narrative(r))
        for bad in ({'override': 'moon'}, {'bear_drawdown_pct': 150}, {'correction_drawdown_pct': 40},
                    {'high_days': 5}, {'cip_mode': 'trade'}):
            with self.assertRaises(ValueError):
                R.load_config(bad)

    def test_refresh_writes_and_carries_slow_values(self):
        class M:
            def candles(self, pid, g, s, e, order=None):
                d, out = s, []
                while d < e:
                    out.append({'start': d.strftime('%Y-%m-%dT00:00:00Z'), 'close': 100.0})
                    d += datetime.timedelta(days=1)
                return out
        calls = []

        def slow():
            calls.append(1)
            return {'fear_greed': 40, 'fear_greed_label': 'Fear', 'btc_dominance_pct': 55.5}
        with tempfile.TemporaryDirectory() as d:
            env = {'OCA_DATA': d}
            os.environ['OCA_DATA'] = d
            for v in ('OCAvar', 'OCAetc'):
                os.environ.pop(v, None)
            now = datetime.datetime(2026, 11, 19, 12, tzinfo=UTC)
            r = R.refresh(M(), env, now, slow)
            self.assertEqual((r['state'], r['fear_greed'], r['btc_dominance_pct']), ('bull', 40, 55.5))
            r = R.refresh(M(), env, now + datetime.timedelta(minutes=5), slow)
            self.assertEqual(len(calls), 1)                               # within the hour: carried over
            self.assertEqual(r['fear_greed'], 40)
            self.assertEqual(R.read(env)['state'], 'bull')
            hist = open(os.path.join(d, 'var', 'oca_market', 'regime_history.jsonl')).read().splitlines()
            self.assertEqual(len(hist), 1)                                # same state and day: one line


if __name__ == '__main__':
    unittest.main()
