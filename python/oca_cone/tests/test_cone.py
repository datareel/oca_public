# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import os
import math
import random
import unittest

from oca_common import clock
from oca_cone import fit as F
from oca_cone import spec


def hourly(start, n, sig, seed, drift=0.0):
    rng = random.Random(seed)
    t, p, out = start.timestamp(), 100.0, []
    for _ in range(n):
        p *= math.exp(rng.gauss(drift, sig))
        out.append((t, p))
        t += 3600
    return out


class ConeTest(unittest.TestCase):
    def test_spec(self):
        self.assertEqual(spec.regime(-0.05), 'btc_down')
        self.assertEqual(spec.regime(None), 'btc_flat')
        q = spec.baseline(0.01, 4)
        self.assertAlmostEqual(q[4], 1.2815515655446004 * 0.02)
        self.assertEqual(spec.evaluate(None, 0.01, '4h', 4, 'btc_up'), q)
        model = {'heads': {'4h': {'inner': 0.5, 'outer': 2.0, 'lean': {'btc_up': 1.0}}}}
        e = spec.evaluate(model, 0.01, '4h', 4, 'btc_up')
        self.assertAlmostEqual(e[2], 0.02)
        self.assertAlmostEqual(e[4] - e[2], q[4] * 2.0)
        self.assertLess(spec.sigma([100, 101]), 0.02)

    def test_sample_and_fit_on_a_random_walk(self):
        """On a random walk at the measured volatility the fitted bands stay near 1 and no head beats the baseline."""
        samples = []
        for d in range(20):
            day = datetime.date(2026, 10, 1) + datetime.timedelta(days=d)
            origin = datetime.datetime.combine(day, datetime.time(9, 0), clock.ET)
            for i in range(8):
                bars = hourly(origin - datetime.timedelta(hours=30), 50, 0.01, seed=d * 100 + i)
                row = {'Trading_Day': day.isoformat(), 'Product': 'C%d-USD' % i}
                s = F.sample(row, origin.strftime('%Y%m%d_%H%M%S'), bars, 0.0)
                self.assertIsNotNone(s)
                samples.append(s)
        self.assertEqual(set(samples[0]['z']), set(spec.HORIZONS))
        m = F.fit(samples)
        for h in ('1h', '4h'):
            self.assertTrue(0.7 < m['heads'][h]['inner'] < 1.3, (h, m['heads'][h]))
        sel = F.fit_selected(samples)
        self.assertEqual(set(sel['backtest']), set(spec.HORIZONS))
        for h, b in sel['backtest'].items():
            self.assertTrue(0.6 < b['coverage_80'] < 0.95, (h, b))

    def test_no_peeking_at_open_bars(self):
        day = datetime.date(2026, 10, 1)
        origin = datetime.datetime.combine(day, datetime.time(9, 30), clock.ET)
        bars = hourly(origin - datetime.timedelta(hours=10), 30, 0.01, seed=3)
        s = F.sample({'Trading_Day': day.isoformat(), 'Product': 'X-USD'}, origin.strftime('%Y%m%d_%H%M%S'), bars)
        last_closed = max(t for t, _ in bars if t + 3600 <= origin.timestamp())
        self.assertEqual(s['price'], dict(bars)[last_closed])


if __name__ == '__main__':
    unittest.main()


class GuardsAndScoreTest(unittest.TestCase):
    def test_zero_closes_do_not_crash(self):
        day = datetime.date(2026, 10, 1)
        origin = datetime.datetime.combine(day, datetime.time(9, 0), clock.ET)
        bars = hourly(origin - datetime.timedelta(hours=10), 30, 0.01, seed=4)
        zero_origin = [(t, 0.0 if t + 3600 <= origin.timestamp() else c) for t, c in bars]
        self.assertIsNone(F.sample({'Trading_Day': day.isoformat(), 'Product': 'X'}, origin.strftime('%Y%m%d_%H%M%S'),
                                   zero_origin))
        zero_after = [(t, 0.0 if t + 3600 > origin.timestamp() else c) for t, c in bars]
        self.assertIsNone(F.sample({'Trading_Day': day.isoformat(), 'Product': 'X'}, origin.strftime('%Y%m%d_%H%M%S'),
                                   zero_after))

    def test_score_day(self):
        import tempfile
        from unittest import mock
        from oca_apis import records
        from oca_cone import cli
        from oca_db import jsonl
        from oca_db.feeds import forecast as feed
        day = datetime.date(2026, 11, 18)
        origin = datetime.datetime.combine(day, datetime.time(9, 32), clock.ET)
        start = datetime.datetime.combine(day, datetime.time(0, 0), clock.ET).astimezone(clock.UTC)

        class Market:
            def candles(self, product_id, granularity, a, b):
                out, t = [], start
                while t < b:
                    out.append(records.ordered({'product_id': product_id, 'start': records.utc_iso(t), 'open': 100.0,
                                                'high': 101.0, 'low': 99.0, 'close': 100.0 + (t - start).seconds / 3600,
                                                'volume': 1.0, 'source': 'x'}, records.CANDLE))
                    t += datetime.timedelta(hours=1)
                return [r for r in out if a <= datetime.datetime.strptime(r['start'], '%Y-%m-%dT%H:%M:%SZ')
                        .replace(tzinfo=clock.UTC) < b]

        with tempfile.TemporaryDirectory() as d, mock.patch.dict('os.environ', {'OCA_DATA': d}):
            for v in ('OCAvar',):
                os.environ.pop(v, None)
            objs = feed.run_objects(day, origin.strftime('%Y%m%d_%H%M%S'),
                                    [{'product_id': 'SOL-USD', 'price': 109.0, 'sigma': 0.01, 'hours_to_flat': 14.4}])
            jsonl.append('forecast', day, objs)
            now = origin + datetime.timedelta(hours=5)
            cli.score_day(Market(), None, day, now=now.astimezone(clock.UTC))
            rows = jsonl.read(jsonl.feed_path('forecast', day))
            scores = {r['parent'].rsplit(':', 1)[1]: r for r in rows if r['class'] == 'ForecastScore'}
            self.assertEqual(sorted(scores), ['1h', '4h'])               # 12h and the flatten have not ended
            # 1h: origin 09:32 -> end 10:32 ET; the last bar ending in (09:32, 10:32] is 09:00-10:00 (close at 10:00)
            self.assertEqual(scores['1h']['scored_time'], '2026-11-18T15:00:00Z')
            self.assertEqual(scores['1h']['actual'], 109.0)
            cli.score_day(Market(), None, day, now=now.astimezone(clock.UTC))
            self.assertEqual(len([r for r in jsonl.read(jsonl.feed_path('forecast', day))
                                  if r['class'] == 'ForecastScore']), 2)


def daily(start, n, sig, seed):
    rng = random.Random(seed)
    t, p, out = start.timestamp(), 100.0, []
    for _ in range(n):
        p *= math.exp(rng.gauss(0, sig))
        out.append((t, p))
        t += 86400
    return out


class HoldConeTest(unittest.TestCase):
    def test_tam_samples_fit_and_feed(self):
        samples = []
        for d in range(20):
            day = datetime.date(2026, 9, 1) + datetime.timedelta(days=d)
            origin = datetime.datetime.combine(day, datetime.time(14, 37), clock.ET)
            for i in range(6):
                bars = daily(datetime.datetime.combine(day, datetime.time(0), clock.UTC) - datetime.timedelta(days=40),
                             60, 0.03, seed=d * 10 + i)
                s = F.sample_hold({'Product': 'C%d-USD' % i}, origin.strftime('%Y%m%d_%H%M%S'), bars, 0.0, 'tam')
                self.assertIsNotNone(s)
                samples.append(s)
        self.assertEqual(set(samples[0]['z']), set(spec.MODELS['tam']['horizons']))
        # the origin price is the close of the last daily bar that ENDED by the run time
        m = F.fit_selected(samples, model='tam')
        self.assertEqual(m['model'], 'tam')
        self.assertEqual(set(m['backtest']), set(spec.MODELS['tam']['horizons']))
        self.assertNotIn('model', F.fit(samples[:5]))               # CIP's file keeps its bytes
        from oca_db.feeds import forecast as feed
        objs = feed.run_objects('2026-09-20', '20260920_143700', [{'product_id': 'C1-USD', 'price': 100.0,
                                                                  'sigma': 0.03, 'hours_to_flat': 0.0}], m,
                                model_name='tam')
        run = next(o for o in objs if o['class'] == 'ForecastRun')
        self.assertEqual((run['event_id'], run['model']), ('forecast:2026-09-20:run:tam:20260920_143700', 'tam'))
        hz = [o for o in objs if o['class'] == 'ForecastHorizon']
        self.assertEqual([o['horizon'] for o in hz], list(spec.MODELS['tam']['horizons']))
        h7 = next(o for o in hz if o['horizon'] == '7d')
        self.assertAlmostEqual(h7['log_q'][4] - h7['log_q'][2],
                               1.2815515655446004 * 0.03 * math.sqrt(7) * m['heads']['7d']['outer'], places=9)
        self.assertEqual(next(o for o in objs if o['class'] == 'Forecast')['pick'], '')
