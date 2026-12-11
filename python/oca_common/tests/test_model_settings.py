# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import argparse
import json
import os
import tempfile
import unittest
from dataclasses import dataclass

from oca_common import model_settings as MS


@dataclass
class S:
    top: int = 10
    min_score: float = 55.0
    book: bool = True
    source: str = 'auto'
    quotes: tuple = ('USD',)


class ModelSettingsTest(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.root = self.d.name
        os.makedirs(os.path.join(self.root, 'etc'))

    def tearDown(self):
        self.d.cleanup()

    def write(self, doc):
        with open(os.path.join(self.root, 'etc', 'oca_x.json'), 'w') as f:
            f.write(doc if isinstance(doc, str) else json.dumps(doc))

    def problems(self):
        p = os.path.join(self.root, 'var', MS.PROBLEMS_FILE)
        return json.load(open(p)) if os.path.exists(p) else {}

    def test_no_file_defaults(self):
        s, prob = MS.load(self.root, 'oca_x', S)
        self.assertEqual((s, prob), (S(), ''))

    def test_file_then_flags(self):
        self.write({'top': 5, 'min_score': 60, 'quotes': ['USD', 'USDC'], 'book': False})
        s, prob = MS.load(self.root, 'oca_x', S, cli={'top': 7})
        self.assertEqual((s.top, s.min_score, s.quotes, s.book, prob), (7, 60.0, ('USD', 'USDC'), False, ''))

    def test_bad_file_refused_whole_and_recorded(self):
        for doc, word in (({'top': 5, 'nope': 1}, 'unknown keys: nope'), ({'top': 5.5}, 'whole number'),
                          ({'book': 1}, 'true or false'), ({'quotes': 'USD'}, 'JSON array'),
                          ({'min_score': True}, 'a number'), ('{bad json', '')):
            self.write(doc)
            s, prob = MS.load(self.root, 'oca_x', S, cli={'source': 'coinbase'})
            self.assertEqual(s, S(source='coinbase'))                 # defaults + flags, nothing from the file
            self.assertIn(word, prob)
            self.assertIn(word, self.problems()['oca_x']['error'])
        self.write({'top': 3})
        s, prob = MS.load(self.root, 'oca_x', S)
        self.assertEqual((s.top, prob, self.problems()), (3, '', {}))   # a good file clears the record

    def test_float_field_with_whole_default(self):
        # min_quote_volume: float = 1_000_000 (an int literal): a fractional value is a good float
        from oca_fam.model import FamSettings
        self.assertEqual(MS.parse({'min_market_cap': 5e8, 'min_quote_volume': 250000.5}, FamSettings),
                         {'min_market_cap': 5e8, 'min_quote_volume': 250000.5})
        self.assertIsInstance(MS.parse({'min_market_cap': 5}, FamSettings)['min_market_cap'], float)
        with self.assertRaises(MS.SettingsFileError):
            MS.parse({'pool': 1.5}, FamSettings)

    def test_allowed_keys(self):
        with self.assertRaises(MS.SettingsFileError):
            MS.parse({'source': 'x'}, S, keys=('top',))
        self.assertEqual(MS.parse({'top': 1}, S, keys=('top',)), {'top': 1})

    def test_given_flags_only(self):
        p = argparse.ArgumentParser()
        p.add_argument('products', nargs='*')
        p.add_argument('--top', type=int, default=10)
        p.add_argument('--min-score', type=float, default=55.0)
        self.assertEqual(MS.given(p, ['BTC', '--top', '10'], ['top', 'min_score']), {'top': 10})
        self.assertEqual(MS.given(p, [], ['top', 'min_score']), {})

    def test_cip_keys_are_settings_fields(self):
        from oca_cip.config import Settings
        import dataclasses
        names = {f.name for f in dataclasses.fields(Settings)}
        self.assertTrue(set(MS.CIP_KEYS) <= names)
        self.assertEqual(names - set(MS.CIP_KEYS), {'site_url', 'extra'})

    def test_cip_run_reads_its_file(self):
        from oca_cip.cli import build_parser, settings_for_run
        with open(os.path.join(self.root, 'etc', 'oca_cip.json'), 'w') as f:
            json.dump({'daytrade_top': 5, 'min_score': 70, 'always': ['BTC-USD']}, f)
        p = build_parser()
        argv = ['--min-score', '40', '--no-book']
        s = settings_for_run(p, p.parse_args(argv), argv, self.root)
        self.assertEqual((s.daytrade_top, s.min_score, s.book, s.always, s.candidates), (5, 40.0, False, ('BTC-USD',), 40))


if __name__ == '__main__':
    unittest.main()
