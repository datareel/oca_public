# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The CIP regression corrections in the trader only when the owner turns them on (oca_regression/human.py): off by
default, on, strength, frozen fit, an old fit, the ledger lines. The C++ twin is replayed by oca_prod's
manual_parity.py (regression drops)."""

import datetime
import json
import tempfile
import unittest
from pathlib import Path

from oca_regression import human, store


def fit(generated='2026-11-20T01:00:00-05:00'):
    return {'schema': store.SCHEMA, 'model': 'cip', 'host': 'test', 'generated': generated,
            'list': {'score_offset': -2.0, 'dip_factor': 0.8, 'target_factor': 0.9, 'stop_factor': 1.0,
                     'features_active': False, 'features': {}}}


class OverrideTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.now = datetime.datetime(2026, 11, 20, 10, 0).astimezone()
        p = store.corrections_file('cip', self.root)
        p.parent.mkdir(parents=True)
        p.write_text(json.dumps(fit()))

    def tearDown(self):
        self.tmp.cleanup()

    def human(self, doc):
        p = store.override_file('cip', 'human.json', self.root)
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(json.dumps(doc) if not isinstance(doc, str) else doc)

    def test_off_by_default(self):
        self.assertEqual(human.cip_corrections(self.root, self.now), ({}, ''))
        self.human('{torn')
        self.assertEqual(human.cip_corrections(self.root, self.now), ({}, ''))
        self.human({'apply': False})
        self.assertEqual(human.cip_corrections(self.root, self.now), ({}, ''))

    def test_on_and_strength(self):
        self.human({'apply': True, 'reason': 'try it'})
        f, src = human.cip_corrections(self.root, self.now)
        self.assertEqual(f['list']['score_offset'], -2.0)
        self.assertIn('human: on (try it)', src)
        self.human({'apply': True, 'strength': 0.5})
        f, src = human.cip_corrections(self.root, self.now)
        self.assertEqual((f['list']['score_offset'], f['list']['dip_factor'], f['list']['target_factor']), (-1.0, 0.9, 0.95))
        self.assertIn('strength 0.50', src)

    def test_frozen_and_old(self):
        old = self.now + datetime.timedelta(hours=40)
        self.human({'apply': True})
        f, src = human.cip_corrections(self.root, old)
        self.assertEqual(f, {})
        self.assertIn('h old', src)
        fz = store.override_file('cip', 'frozen.json', self.root)
        fz.write_text(json.dumps(fit()))
        self.human({'apply': True, 'freeze': True})
        f, src = human.cip_corrections(self.root, old)       # a frozen fit has no age limit
        self.assertEqual(f['list']['dip_factor'], 0.8)
        self.assertIn('frozen fit', src)


if __name__ == '__main__':
    unittest.main()
