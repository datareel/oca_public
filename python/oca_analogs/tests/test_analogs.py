# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import unittest

from oca_analogs import search


def rec(day, prod, rvol, chg, net):
    return {'trading_day': day, 'product': prod, 'entered': True, 'net_pct': net,
            'features': {'RVOL': rvol, 'Change_4h': chg, 'Change_24h': chg * 2, 'ATR_Pct': 0.01 * rvol, 'RSI_14': 50 + rvol,
                         'Spread_Pct': 0.1, 'Runup_P70': 0.05, 'Reward_Risk': 1.5, 'Peak_State': 'in',
                         'Weekend': False}}


class AnalogsTest(unittest.TestCase):
    def test_nearest_finds_the_like_ones(self):
        corpus = [rec('2026-10-%02d' % (i + 1), 'H%d-USD' % i, 6.0, 0.10, 0.03) for i in range(5)] + \
                 [rec('2026-10-%02d' % (i + 1), 'L%d-USD' % i, 1.0, -0.02, -0.02) for i in range(5)]
        res = search.nearest({'RVOL': 6.2, 'Change_4h': 0.11, 'Change_24h': 0.2, 'ATR_Pct': 0.06, 'RSI_14': 56,
                              'Spread_Pct': 0.1, 'Runup_P70': 0.05, 'Reward_Risk': 1.5, 'Peak_State': 'in',
                              'Weekend': False}, corpus, k=5)
        self.assertEqual(res['n'], 5)
        self.assertTrue(all(c['product'].startswith('H') for c in res['cases']))
        self.assertEqual(res['wins'], 5)
        self.assertIn('5 won', res['summary'])

    def test_too_few_features_is_no_match(self):
        corpus = [rec('2026-10-01', 'A-USD', 2, 0.01, 0.01)]
        self.assertEqual(search.nearest({'RVOL': 2}, corpus)['n'], 0)

    def test_backtest_uses_past_days_only(self):
        corpus = [rec('2026-10-%02d' % (i + 1), 'C%d-USD' % i, 1 + i % 5, 0.01 * (i % 5), 0.01 * (i % 5) - 0.02)
                  for i in range(20)]
        out = search.backtest(corpus, k=5)
        self.assertEqual(out['tested'], 15)
        self.assertGreater(out['spearman'], 0.5)


if __name__ == '__main__':
    unittest.main()
