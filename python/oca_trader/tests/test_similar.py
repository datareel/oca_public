# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import json
import tempfile
import unittest
from pathlib import Path

from oca_trader import similar as S


def ledger(path, rows):
    path.write_text(''.join(json.dumps(r) + '\n' for r in rows))


READS = {'Day_Trade_Score': 37.1, 'Collapse_Risk': 'Moderate', 'Entry_Style': 'Scale in', 'Daily_Trend': 'Bearish',
         'Intraday_Trend': 'Bullish'}


class SimilarTest(unittest.TestCase):
    def test_features_and_similar(self):
        f = S.features(READS, 'winter', 10)
        self.assertEqual((f['score_band'], f['block'], f['regime']), ('30', 'US', 'winter'))
        g = dict(f, block='Asia')                                   # 6 of 7 equal
        self.assertTrue(S.similar(f, g))
        self.assertFalse(S.similar(f, dict(f, block='Asia', regime='bull', daily_trend='Bullish')))
        self.assertFalse(S.similar(f, {'score_band': '30', 'collapse_risk': 'Moderate'}))   # too few compared
        self.assertIsNone(S.score_band(None))
        self.assertEqual(S.block_of(23), 'Asia evening')

    def test_conditions(self):
        c = S.conditions('winter', 11, 'panic', 2, {'n': 4, 'wins': 0, 'avg_net_pct': -0.03})
        self.assertEqual((c['score'], c['size_factor']), (-8, 0.0))
        c = S.conditions('bull', 50, 'bot', 0, {'n': 5, 'wins': 4, 'avg_net_pct': 0.01})
        self.assertEqual((c['score'], c['size_factor'], c['similar']), (1, 1.0, 1))
        self.assertEqual(S.conditions('correction', -1, '', 1, {'n': 1, 'avg_net_pct': -0.5})['size_factor'], 0.5)

    def test_history_and_summary(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            mdir = d / 'virtual'
            mdir.mkdir()
            ledger(mdir / '2026-11-20.jsonl', [
                {'time': '2026-11-20T10:00:00', 'event': 'entry_mode', 'product': 'AAA-USD', 'mode': 'full',
                 'reads': READS},
                {'time': '2026-11-20T10:01:00', 'event': 'placed', 'order_id': 'v1', 'version': 1,
                 'intent': {'product': 'AAA-USD', 'leg': 'b1', 'side': 'BUY', 'order_type': 'LIMIT', 'base_size': 10,
                            'client_order_id': 'b1', 'limit_price': 100.0, 'stop_price': None, 'purpose': 'entry'}},
                {'time': '2026-11-20T10:05:00', 'event': 'status', 'client_order_id': 'b1', 'product': 'AAA-USD',
                 'status': 'FILLED', 'filled_qty': 10, 'filled_price': 100.0, 'fee': 4.0},
                {'time': '2026-11-20T10:06:00', 'event': 'placed', 'order_id': 'v2', 'version': 1,
                 'intent': {'product': 'AAA-USD', 'leg': 'x1', 'side': 'SELL', 'order_type': 'LIMIT', 'base_size': 10,
                            'client_order_id': 'x1', 'limit_price': 95.0, 'stop_price': None, 'purpose': 'exit'}},
                {'time': '2026-11-20T12:00:00', 'event': 'status', 'client_order_id': 'x1', 'product': 'AAA-USD',
                 'status': 'FILLED', 'filled_qty': 10, 'filled_price': 95.0, 'fee': 5.7}])
            ledger(mdir / '2026-11-24.jsonl', [])                  # today: not history
            (d / 'learning.jsonl').write_text(json.dumps(
                {'trading_day': '2026-11-21', 'product': 'BBB-USD', 'entered': True, 'net_pct': 0.02,
                 'features': {'Day_Trade_Score': 33.0, 'Collapse_Risk': 'Moderate', 'Entry_Style': 'Scale in'}}) + '\n'
                + json.dumps({'trading_day': '2026-11-21', 'entered': False, 'net_pct': None, 'features': {}}) + '\n')
            (d / 'regime_history.jsonl').write_text(json.dumps({'last_date': '2026-11-19', 'state': 'bear'}) + '\n')
            h = S.history(mdir, '2026-11-24', d / 'learning.jsonl', d / 'regime_history.jsonl')
            self.assertEqual([x['source'] for x in h], ['trade', 'validation'])
            self.assertEqual(h[0]['features']['regime'], 'bear')
            self.assertAlmostEqual(h[0]['net_pct'], (950 - 1000 - 9.7) / 1000)
            out = S.summarize(S.features(READS, 'bear', 11), h)
            self.assertEqual((out['n'], out['wins']), (2, 1))
            self.assertEqual(out['avg_net_pct'], round((h[0]['net_pct'] + 0.02) / 2, 4))
            self.assertEqual(S.summarize(S.features({}, None, None), h), {'n': 0, 'wins': 0, 'avg_net_pct': None})


if __name__ == '__main__':
    unittest.main()
