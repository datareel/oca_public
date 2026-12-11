# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import json
import os
import random
import tempfile
import unittest
from pathlib import Path

from oca_regression import apply, backtest, cip_model, store


def write_learning(root, days=12, per_day=6, seed=1):
    """Made-up validation records: picks with high relative volume win more than their scores say."""
    rng = random.Random(seed)
    v = root / 'screeners' / 'cip' / 'validation'
    v.mkdir(parents=True)
    picks, blocks = [], []
    for d in range(days):
        day = (datetime.date(2026, 10, 1) + datetime.timedelta(days=d)).isoformat()
        for i in range(per_day):
            rvol = rng.uniform(1, 6)
            win = rng.random() < 0.2 + 0.1 * rvol
            entered = rng.random() < 0.7
            picks.append({'trading_day': day, 'product': 'C%d-USD' % i, 'rank': i + 1, 'predicted_score': round(40 + 2 * rvol, 1),
                          'features': {'Day_Trade_Score': 45, 'RVOL': rvol, 'ATR_Pct': 0.02, 'Runup_P70': 0.05,
                                       'Gain_To_Peak_Pct': 0.09, 'Reward_Risk': 1.5, 'Change_24h': 0.05,
                                       'Spread_Pct': 0.1, 'Warning_Count': rng.choice([0, 1]),
                                       'Collapse_Risk': 'Low', 'Peak_State': 'in', 'Weekend': False},
                          'entered': entered, 'net_pct': (0.02 if win else -0.02) if entered else None,
                          'targets_hit': 1 if win and entered else 0, 'stopped': (not win) and entered})
            for b in cip_model.BLOCKS:
                blocks.append({'trading_day': day, 'product': 'C%d-USD' % i, 'block': b, 'in_peak': b == 'US',
                               'entered': True, 'stopped': False, 'net_pct': 0.01 if b == 'US' else -0.01})
    (v / 'learning.jsonl').write_text('\n'.join(json.dumps(p) for p in picks) + '\n')
    (v / 'learning_blocks.jsonl').write_text('\n'.join(json.dumps(b) for b in blocks) + '\n')


class RegressionTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        write_learning(self.root)

    def tearDown(self):
        self.tmp.cleanup()

    def test_fit_bounds_and_findings(self):
        f = cip_model.fit(self.root)
        lst = f['list']
        self.assertEqual(f['inputs']['days'], 12)
        self.assertTrue(cip_model.CAPS['score_down'] <= lst['score_offset'] <= cip_model.CAPS['score_up'])
        for k, (lo, hi) in (('dip_factor', cip_model.CAPS['dip']), ('target_factor', cip_model.CAPS['target']),
                            ('stop_factor', cip_model.CAPS['stop'])):
            self.assertTrue(lo <= lst[k] <= hi, k)
        self.assertTrue(lst['features_active'])
        self.assertGreater(lst['features']['RVOL']['points_per_sd'], 0)      # more volume did better
        self.assertGreater(f['blocks']['US']['score_offset'], 0)
        self.assertLess(f['blocks']['Asia']['score_offset'], 0)
        self.assertTrue(any('relative volume' in x['text'] for x in f['findings']))

    def test_apply_is_capped(self):
        f = cip_model.fit(self.root)
        adj, why = apply.score_adjustment(f, {'RVOL': 1e9, 'Warning_Count': 0})
        self.assertTrue(-cip_model.CAPS['total'] <= adj <= cip_model.CAPS['total_up'])
        row = {'Day_Trade_Score': 50, 'Reference_Price': 100, 'Buy_Start': 98, 'Stop_Exit': 94,
               'Sell_Target_1': 102, 'Sell_Target_4': 110}
        out = apply.apply_row(f, row)
        self.assertLess(out['Stop_Exit'], out['Buy_Start'])
        self.assertLess(out['Buy_Start'], out['Sell_Target_1'])

    def test_store_round_trip_and_age(self):
        doc = cip_model.fit(self.root)
        store.write('cip', doc, self.root)
        got, why = store.read('cip', self.root)
        self.assertEqual(why, '')
        self.assertEqual(got['model'], 'cip')
        later = datetime.datetime.now() + datetime.timedelta(hours=40)
        self.assertEqual(store.read('cip', self.root, now=later)[0], {})

    def test_backtest_runs_out_of_sample(self):
        with open(self.root / 'screeners' / 'cip' / 'validation' / 'learning.jsonl', 'a') as f:
            f.write('{"trading_day": "2026-10-0\n')                     # a corrupt line is skipped
        out = backtest.run(self.root, warmup=5)
        self.assertEqual(out['tested_days'], 7)
        self.assertIsNotNone(out['spearman_raw'])
        self.assertAlmostEqual(backtest.spearman([1, 2, 3, 4], [1, 2, 3, 4]), 1.0)


if __name__ == '__main__':
    unittest.main()
