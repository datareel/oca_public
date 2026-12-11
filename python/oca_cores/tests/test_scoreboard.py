# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import json
import os
import tempfile
import unittest

from oca_cores import scoreboard as B


def days(root, rows):
    d = os.path.join(root, 'screeners', 'cip', 'trader')
    os.makedirs(d, exist_ok=True)
    with open(os.path.join(d, 'cip_trader_days.csv'), 'w') as f:
        f.write('Day,Trades,Wins,Win_Rate,Net,Fees,Cumulative,Note\n' + ''.join(r + '\n' for r in rows))


class ScoreboardTest(unittest.TestCase):
    def test_build(self):
        with tempfile.TemporaryDirectory() as main:
            os.makedirs(os.path.join(main, 'cores', 'alt'))
            json.dump({'version': 1, 'production': 'public', 'cores': {'public': {}, 'alt': {}}},
                      open(os.path.join(main, 'cores', 'registry.json'), 'w'))
            days(main, ['2026-11-0%d,2,0,,-50,2,,' % i for i in range(1, 9)])
            days(os.path.join(main, 'cores', 'alt'), ['2026-11-0%d,4,3,,20,4,,' % i for i in range(1, 9)])
            os.makedirs(os.path.join(main, 'var', 'oca_market'))
            open(os.path.join(main, 'var', 'oca_market', 'regime_history.jsonl'), 'w').write(
                json.dumps({'last_date': '2026-11-01', 'state': 'winter'}) + '\n')
            b = B.build(main, 'winter')
            prod, alt = b['cores']
            self.assertEqual((prod['core'], prod['all']['trades'], prod['all']['net'], prod['all']['max_drawdown']),
                             ('public', 16, -400.0, -400.0))
            self.assertEqual((alt['all']['expectancy'], alt['regime']['trades']), (5.0, 32))
            self.assertTrue(alt['promote_candidate'])
            self.assertFalse(prod['promote_candidate'])
            self.assertIn('alt 32 trades, net 160.00, PROMOTE?', B.summary(b))
            self.assertEqual(B.build(main, 'bull')['cores'][1]['promote_candidate'], False)   # no trades in bull


    def test_books_marked_to_market(self):
        with tempfile.TemporaryDirectory() as main:
            os.makedirs(os.path.join(main, 'cores', 'alt'))
            json.dump({'version': 1, 'production': 'public', 'cores': {'public': {}, 'alt': {}}},
                      open(os.path.join(main, 'cores', 'registry.json'), 'w'))

            def account(root, book, a):
                d = os.path.join(root, 'trading', 'coinbase', book)
                os.makedirs(d, exist_ok=True)
                json.dump(a, open(os.path.join(d, 'account.json'), 'w'))
            account(main, 'virtual', {'start_cash': 50000, 'cash': 49000.0, 'positions': {'SOL-USD': 0.0}})
            account(main, 'virtual_futures', {'start_cash': 10000.0, 'cash': 9900.0, 'positions': {}})
            account(main, 'virtual_fam', {'start_cash': 25000, 'cash': 20000.0,
                                          'positions': {'ZEC-USD': 10.0, 'DUST-USD': 4.5e-13, 'NEW-USD': 3.0},
                                          'last': {'ZEC-USD': {'price': 600.0}}})
            account(os.path.join(main, 'cores', 'alt'), 'virtual', {'start_cash': 50000, 'cash': 50050.0, 'positions': {}})
            b = B.books(main)
            prod, alt = b['cores']
            fam = prod['books']['virtual_fam']
            self.assertEqual((fam['marked'], fam['net'], fam['open'], fam['unpriced']), (6000.0, 1000.0, 2, 1))
            self.assertEqual(prod['net'], -1000.0 - 100.0 + 1000.0)
            self.assertEqual(alt['net'], 50.0)
            self.assertIn('public (PROD) net -100.00 (cip -1000.00, shorts -100.00, fam 1000.00)', B.books_summary(b))
            self.assertTrue(B.write_books(main, b).endswith('books.json'))


if __name__ == '__main__':
    unittest.main()
