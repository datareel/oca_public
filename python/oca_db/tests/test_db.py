# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import json
import math
import os
import tempfile
import unittest
from pathlib import Path

from oca_cip.config import Paths, Settings
from oca_cip.pipeline import run
from oca_cip.tests import fakes
from oca_db import jsonl, spec
from oca_db.feeds import cip, learn


class SpecTest(unittest.TestCase):
    def test_ids_in_ranges_and_unique(self):
        ids = [c.id for c in spec.CLASSES.values()]
        self.assertEqual(len(ids), len(set(ids)))
        for c in spec.CLASSES.values():
            lo, hi = spec.DATABASES[c.database]
            self.assertTrue(lo <= c.id <= hi, c.name)
            if c.parent:
                self.assertEqual(spec.CLASSES[c.parent].database, c.database, c.name)

    def test_market_matches_the_records(self):
        from oca_apis import records
        coin = [m for m, _ in spec.CLASSES['CoinDay'].members]
        self.assertEqual(coin[:len(records.PRODUCT) - 1], [k for k in records.PRODUCT if k != 'timestamp_utc'])
        book = [m for m, _ in spec.CLASSES['BookSnapshot'].members]
        self.assertEqual(book[:10], [k for k in records.BOOK if k != 'time'])

    def test_make_and_check(self):
        r = jsonl.make('CipDay', 'cip:2026-11-18', day='2026-11-18', weekend=False, flatten_time='23:55',
                       narrative='x', node='n1')
        self.assertEqual(list(r), ['class', 'event_id', 'time_us', 'node', 'src', 'src_off', 'day', 'weekend',
                                   'flatten_time', 'narrative'])
        with self.assertRaises(ValueError):
            jsonl.make('CipDay', 'cip:x', nope=1)
        with self.assertRaises(ValueError):
            jsonl.make('CipRun', 'cip:x:run:1')                 # a CipRun needs its parent
        with self.assertRaises(ValueError):
            spec.check_row({'class': 'CipDay', 'event_id': 'e', 'weekend': 'yes'})
        self.assertTrue(math.isnan(jsonl.clean('', 'f64')))
        self.assertIsNone(jsonl.clean(float('nan'), 'flag'))
        self.assertEqual(jsonl.clean(float('nan'), 'string'), '')


class FeedTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.env = {'OCA_DATA': str(self.root / 'oca_data')}

    def tearDown(self):
        self.tmp.cleanup()

    def test_cip_run_feed(self):
        paths = Paths(self.root / 'run')
        result = run(['ETH-USD'], Settings(), paths, fakes.FakeProvider(), fakes.NOW if hasattr(fakes, 'NOW')
                     else fakes.END)
        path, n = cip.feed_run(paths.reports, result.stamp, 'public', env=self.env)
        counts = jsonl.check(path)
        self.assertEqual(counts['CipDay'], 1)
        self.assertEqual(counts['CipRun'], 1)
        self.assertEqual(counts['ScanRow'], len(result.results))
        self.assertEqual(counts['ListPick'], len(result.daytrade))
        self.assertEqual(n, sum(counts.values()))
        self.assertEqual(cip.feed_run(paths.reports, result.stamp, 'public', env=self.env)[1], 0)   # run again
        rows = jsonl.read(path)
        pick = next(r for r in rows if r['class'] == 'ListPick')
        self.assertEqual(pick['scan'], pick['event_id'].replace(':pick:', ':scan:'))
        self.assertTrue(pick['narrative'].startswith('Rank 1 '))

    def test_unknown_column_is_refused(self):
        paths = Paths(self.root / 'run')
        result = run([], Settings(), paths, fakes.FakeProvider(), fakes.END)
        import pandas as pd
        f = paths.reports / 'cip_daytrade_top10.csv'
        df = pd.read_csv(f)
        df['Brand_New'] = 1
        df.to_csv(f, index=False)
        with self.assertRaises(ValueError) as cm:
            cip.feed_run(paths.reports, result.stamp, env=self.env)
        self.assertIn('Brand_New', str(cm.exception))

    def test_learn_feed(self):
        from oca_trader.tests import test_trader as T
        tp = T.TradePaths(self.root / 'tr')
        tp.create('virtual')
        plan = self.root / 'plan.csv'
        T.write_plan(plan, [T.plan_row()])
        clock = T.Clock('10:00')
        bars = T.Bars(clock)
        env = (tp, plan, clock, bars)
        T.make_trader(env).cycle()
        bars.at('10:00', 100, 100.1, 98.6, 99.8)
        clock.set('10:10')
        T.make_trader(env).cycle()
        bars.at('10:15', 100, 101.6, 99.9, 101.2)
        clock.set('10:25')
        T.make_trader(env).cycle()
        bars.base = 100.5
        clock.set('23:55')
        T.make_trader(env).cycle()
        path, n = learn.feed_day(tp.ledger_file('virtual', T.DAY), env=self.env)
        counts = jsonl.check(path)
        self.assertEqual((counts['TradeDay'], counts['TradeBook'], counts['Trade'], counts['Lesson']), (1, 1, 1, 1))
        self.assertGreaterEqual(counts['Fill'], 2)
        rows = jsonl.read(path)
        book = next(r for r in rows if r['class'] == 'TradeBook')
        self.assertTrue(book['flattened'])
        lesson = next(r for r in rows if r['class'] == 'Lesson')
        self.assertIn('win', lesson['tags'])


if __name__ == '__main__':
    unittest.main()


class ForecastFeedTest(unittest.TestCase):
    def test_objects_and_score(self):
        from oca_cone import spec as cspec
        from oca_db.feeds import forecast
        picks = [{'product_id': 'SOL-USD', 'price': 100.0, 'sigma': 0.01, 'hours_to_flat': 6.0}]
        model = {'format': 1, 'fit_date': '2026-11-18', 'heads': {'1h': {'inner': 0.9, 'outer': 0.9, 'lean': {}},
                                                                   'flat': {'dropped': 'x'}}}
        objs = forecast.run_objects('2026-11-18', '20261118_093200', picks, model)
        names = [o['class'] for o in objs]
        self.assertEqual(names.count('ForecastHorizon'), len(cspec.HORIZONS))
        h1 = next(o for o in objs if o['class'] == 'ForecastHorizon' and o['horizon'] == '1h')
        flat = next(o for o in objs if o['class'] == 'ForecastHorizon' and o['horizon'] == 'flat')
        self.assertEqual((h1['head'], flat['head']), ('model', 'base'))
        self.assertTrue(h1['q10'] < h1['q50'] < h1['q90'])
        sc = forecast.score_object(h1['event_id'], 100.5, 100.0, h1['log_q'], cspec.baseline(0.01, 1),
                                   '2026-11-18T15:32:00Z')
        self.assertTrue(sc['in80'])
        with tempfile.TemporaryDirectory() as d:
            path, n = jsonl.append('forecast', datetime.date(2026, 11, 18), objs + [sc], {'OCA_DATA': d})
            self.assertEqual(jsonl.check(path)['ForecastScore'], 1)


class RealtimeJournalSettingsTest(unittest.TestCase):
    def test_market_events(self):
        from oca_db.feeds import realtime
        rows = [{'product_id': 'X-USD', 'timestamp_utc': '2026-11-18T10:00:00Z', 'change_24h_pct': 5.0, 'price': 1,
                 'status': 'online', 'new': True},
                {'product_id': 'X-USD', 'timestamp_utc': '2026-11-18T10:15:00Z', 'change_24h_pct': 12.0, 'price': 1.1,
                 'status': 'online', 'new': True},
                {'product_id': 'X-USD', 'timestamp_utc': '2026-11-18T10:30:00Z', 'change_24h_pct': 13.0, 'price': 1.1,
                 'status': 'online', 'cancel_only': True, 'new': True}]
        ev = realtime.market_events(rows)
        self.assertEqual([e['kind'] for e in ev], ['listing', 'move', 'status'])
        self.assertIn('cancel_only None -> True', ev[2]['note'])
        objs = realtime.objects(datetime.date(2026, 11, 18), rows,
                                [('coinbase', 'virtual', 'dev', [{'time': '2026-11-18T10:01:00', 'event': 'refused',
                                                                 'product': 'X-USD', 'reason': 'thin book'},
                                                                {'time': '2026-11-18T10:01:00', 'event': 'cycle_ok'}])],
                                [('oca_cip_manager', [{'job': 'cip', 'slot': 1, 'start': 1795010400.0,
                                                       'end': 1795010460.0, 'rc': 0, 'why': 'schedule'}])])
        names = [o['class'] for o in objs]
        self.assertEqual(names.count('TraderEvent'), 1)
        self.assertEqual(names.count('ServiceStatus'), 1)
        with tempfile.TemporaryDirectory() as d:
            path, n = jsonl.append('realtime', datetime.date(2026, 11, 18), objs, {'OCA_DATA': d})
            self.assertEqual(jsonl.check(path)['MarketEvent'], 3)

    def test_journal(self):
        from oca_db.feeds import journal
        ledger = [{'time': '2026-11-18T10:00:00', 'event': 'refused', 'product': 'A-USD',
                   'reason': 'day trade score 38 under 45'},
                  {'time': '2026-11-18T10:05:00', 'event': 'refused', 'product': 'A-USD',
                   'reason': 'day trade score 41 under 45'},
                  {'time': '2026-11-18T10:05:00', 'event': 'placed',
                   'intent': {'product': 'B-USD', 'purpose': 'entry', 'client_order_id': 'b1'}}]
        outcomes = [{'Product': 'A-USD', 'Outcome': 'Win', 'Net_Pct': 0.04},
                    {'Product': 'B-USD', 'Outcome': 'Win', 'Net_Pct': 0.02},
                    {'Product': 'C-USD', 'Outcome': 'Loss', 'Net_Pct': -0.01}]
        objs = journal.objects(datetime.date(2026, 11, 18), ledger, outcomes, list_stamp='20261118_003200')
        ref = [o for o in objs if o['class'] == 'Refusal']
        self.assertEqual((len(ref), ref[0]['count']), (1, 2))            # one reason, counted twice
        miss = [o for o in objs if o['class'] == 'Missed']
        self.assertEqual([m['product_id'] for m in miss], ['A-USD'])
        self.assertIn('score', miss[0]['why_not'])
        card = objs[-1]
        self.assertEqual((card['refused'], card['missed_wins'], card['picks_won'], card['picks']), (2, 1, 2, 3))

    def test_journal_loss_reviews(self):
        from oca_db.feeds import journal
        rec = {'id': 'loss:2026-11-18:virtual:A-USD:1', 'product': 'A-USD', 'side': 'long', 'net': -12.5,
               'causes': ['weekend'], 'regime': {'state': 'bull'}, 'news': [{'title': 'x'}], 'final': True,
               'narrative': 'A-USD long lost.'}
        objs = journal.loss_objects('2026-11-18', [rec])
        self.assertEqual((objs[0]['class'], objs[0]['regime'], objs[0]['news_count'], objs[0]['net']),
                         ('LossReview', 'bull', 1, -12.5))
        with tempfile.TemporaryDirectory() as d:
            day = journal.objects(datetime.date(2026, 11, 18), [])[0]          # JournalDay first, as feed_day
            path, n = jsonl.append('journal', datetime.date(2026, 11, 18), [day] + objs, {'OCA_DATA': d})
            self.assertEqual(jsonl.check(path)['LossReview'], 1)

    def test_settings_history(self):
        from oca_db.feeds import settings
        with tempfile.TemporaryDirectory() as d:
            env = {'OCA_DATA': d}
            os.makedirs(os.path.join(d, 'trading'))
            p = os.path.join(d, 'trading', 'trade_settings.json')
            json.dump({'max_open_positions': 3}, open(p, 'w'))
            day = datetime.date(2026, 11, 18)
            path, n = settings.feed_day(day, env)
            self.assertEqual(n, 2)                                          # day + first snapshot
            self.assertEqual(settings.feed_day(day, env)[1], 0)             # unchanged: nothing
            json.dump({'max_open_positions': 5, 'virtual_cash': 20000}, open(p, 'w'))
            path, n = settings.feed_day(day, env)
            ch = [r for r in jsonl.read(path) if r['class'] == 'SettingsChange']
            self.assertEqual(sorted((c['key'], c['old'], c['new']) for c in ch),
                             [('max_open_positions', '3', '5'), ('virtual_cash', '', '20000')])
            jsonl.check(path)
