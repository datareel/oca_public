# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import dataclasses
import json
import tempfile
import unittest
from pathlib import Path

from oca_trader import settings_catalog as C
from oca_trader import settings_store as S
from oca_trader.settings import TradeSettings


class CatalogTest(unittest.TestCase):
    def test_every_field_once_with_group_and_help(self):
        cat = C.catalog()
        self.assertEqual([s.key for s in cat], [f.name for f in dataclasses.fields(TradeSettings)])
        by = {s.key: s for s in cat}
        self.assertEqual(by['virtual_touch_fill_prob'].group, 'The virtual fill model')
        self.assertEqual(by['live_max_daily_loss'].group, 'Live')
        self.assertTrue(by['live_max_daily_loss'].live_only)
        self.assertEqual((by['entry_start'].kind, by['downtrend_gate'].kind), ('time', 'choice'))
        self.assertIn('USDC', by['live_quote'].help)                 # a continued comment line joins the help
        self.assertTrue(all(s.help for s in cat))
        lm = by['live_max_order_dollars']                            # oca_prod's key (11/20): same name and default
        self.assertEqual((lm.kind, lm.default, lm.group, lm.live_only, lm.risk), ('float', 300.0, 'Live', True, False))

    def test_text(self):
        self.assertEqual(C.from_text('float', ' 2.5 '), 2.5)
        self.assertEqual(C.from_text('symbols', 'btc-usd; eth-usd'), ['BTC-USD', 'ETH-USD'])
        for kind, text in (('int', '2.5'), ('time', '25:00'), ('bool', 'maybe')):
            with self.assertRaises(ValueError):
                C.from_text(kind, text)
        with self.assertRaises(ValueError):
            C.from_text('choice', 'never', 'downtrend_gate')


class StoreTest(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        root = Path(self.d.name)
        self.file = root / 'trading' / 'trade_settings.json'
        self.file.parent.mkdir()
        self.file.write_text(json.dumps({'max_open_positions': 4}))
        self.st = S.Store(self.file, root / 'db' / 'settings')

    def tearDown(self):
        self.d.cleanup()

    def test_save_backup_history_restore(self):
        m = __import__('oca_trader.settings_gui', fromlist=['Model']).Model(self.st)
        self.assertEqual(m.set_text('max_daily_loss', 'abc'), 'a number, like 2.5')
        self.assertTrue(m.problems())
        self.assertEqual(m.set_text('max_daily_loss', '400'), '')
        self.assertEqual(m.set_text('max_open_positions', '3'), '')          # back to the default: dropped
        with self.assertRaises(S.SaveError):
            m.save('')                                                       # a note is needed
        rec = m.save('smaller loss cap', actor='test')
        self.assertEqual(json.loads(self.file.read_text()), {'max_daily_loss': 400.0})
        self.assertEqual(sorted(c['key'] for c in rec['changes']), ['max_daily_loss', 'max_open_positions'])
        self.assertEqual(len(list((self.st.root / 'backups').iterdir())), 1)
        self.st.restore(self.st.history()[-1], 'undo', actor='test')
        self.assertEqual(json.loads(self.file.read_text()), {'max_open_positions': 4})
        self.assertEqual(len(self.st.history()), 2)

    def test_refusals(self):
        loaded = self.st.read()
        self.file.write_text(json.dumps({'max_open_positions': 5}))          # someone else saved
        with self.assertRaises(S.StaleError):
            self.st.save({'max_daily_loss': 400.0}, loaded, 'x')
        loaded = self.st.read()
        for bad in ({'entry_end': '23:59'}, {'max_daily_loss': 0}, {'max_risk_per_trade': 5000.0},
                    {'downtrend_gate': 'block'}):
            with self.assertRaises(S.SaveError):
                self.st.save(bad, loaded, 'x')
        self.st.save({'downtrend_gate': 'block'}, loaded, 'the owner OK', confirm_block=True)
        self.assertEqual(json.loads(self.file.read_text())['downtrend_gate'], 'block')

    def test_impact_words(self):
        lines = S.impact({'max_open_positions': 2, 'downtrend_gate': 'block'})
        self.assertTrue(any('At most 2 coins' in l for l in lines))
        self.assertTrue(any('BLOCKS' in l for l in lines))


if __name__ == '__main__':
    unittest.main()
