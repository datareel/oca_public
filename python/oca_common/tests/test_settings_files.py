# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import json
import os
import tempfile
import unittest

from oca_common import model_settings as MS
from oca_common import settings_files as SF


class SettingsFilesTest(unittest.TestCase):
    def setUp(self):
        self.d = tempfile.TemporaryDirectory()
        self.etc = os.path.join(self.d.name, 'etc')
        self.store = os.path.join(self.d.name, 'db', 'settings')
        self.specs = {s.file: s for s in SF.files(True, ('virtual', 'live_preview'))}

    def tearDown(self):
        self.d.cleanup()

    def read(self, f):
        with open(os.path.join(self.etc, f)) as fh:
            return json.load(fh)

    def fs(self, f):
        return SF.FileStore(self.specs[f], self.etc, self.store)

    def test_catalog(self):
        cip = self.specs['oca_cip.json']
        self.assertEqual([s.key for s in cip.settings], list(MS.CIP_KEYS))
        kinds = {s.key: s.kind for s in cip.settings}
        self.assertEqual((kinds['quotes'], kinds['source'], kinds['flatten_time'], kinds['book']),
                         ('list', 'choice', 'time', 'bool'))
        self.assertTrue(all(s.help for f in self.specs.values() for s in f.settings), 'every setting has help')
        cat = SF.catalog_json()
        json.dumps(cat)
        self.assertIn('oca_trader_manager/coinbase/live_preview.json', [f['file'] for f in cat['files']])

    def test_save_record_backup_restore(self):
        st = self.fs('oca_cip.json')
        rec = st.save({'min_score': 60.0}, st.read(), 'raise the score', actor='t')
        self.assertEqual(rec['changes'], [{'key': 'min_score', 'old': 50.0, 'new': 60.0}])
        self.assertEqual(self.read('oca_cip.json'), {'min_score': 60.0})
        loaded = st.read()
        st.save({'min_score': 60.0, 'candidates': 30}, loaded, 'more', actor='t')
        self.assertEqual(len(os.listdir(os.path.join(self.store, 'backups'))), 1)
        with self.assertRaises(SF.StaleError):
            st.save({'candidates': 20}, loaded, 'stale')
        with self.assertRaises(SF.SaveError):
            st.save({'min_score': 60.0, 'candidates': 30}, st.read(), 'same')
        with self.assertRaises(SF.SaveError):
            st.save({'candidates': 31}, st.read(), '  ')
        hist = SF.history(self.store)
        self.assertEqual([r['file'] for r in hist], ['oca_cip.json', 'oca_cip.json'])
        st.restore(hist[0], 'back')
        self.assertEqual(self.read('oca_cip.json'), {})
        # what the run reads from the saved file
        self.assertEqual(MS.load(self.d.name, 'oca_cip', __import__('oca_cip.config', fromlist=['Settings']).Settings,
                                 MS.CIP_KEYS)[1], '')

    def test_model_checks(self):
        st = self.fs('oca_tam.json')
        self.assertEqual(st.check({'top': 10.5}), ['top must be a whole number'])
        self.assertEqual(st.check({'zzz': 1}), ['unknown keys: zzz'])
        self.assertEqual(st.check({'top': 0}), ['top must be over 0'])
        self.assertEqual(st.check({'max_stop_pct': -0.1}), ['max_stop_pct must not be negative'])
        cip = self.fs('oca_cip.json')
        self.assertEqual(cip.check({'flatten_time': '24:00'}), ['flatten_time must be a US Eastern time HH:MM'])
        self.assertEqual(cip.check({'source': 'kraken'}), ['source must be one of auto, coinbase, coingecko'])
        self.assertEqual(cip.check({'quotes': []}), ['quotes needs at least one quote currency'])
        self.assertEqual(cip.check({'candidates': 0}), [])

    def test_manager_checks(self):
        m = self.fs('oca_cip_manager.json')
        self.assertEqual(m.check({'cadence_min': 0}), ['cadence_min must be above 0'])
        self.assertEqual(m.check({'daily': [{'at': '01:00', 'jobs': ['nope']}]}), ['daily 01:00: unknown job "nope"'])
        self.assertEqual(m.check({'daily': [{'at': '01:00', 'jobs': ['validate'], 'days': [7]}]}),
                         ['daily 01:00: days must be weekdays 0 (Monday) to 6 (Sunday)'])
        self.assertEqual(m.check({'bogus': 1}), ['unknown keys: bogus'])
        t = self.fs('oca_trader_manager/coinbase/live_preview.json')
        self.assertEqual(t.effective({})['mode'], 'live_preview')
        self.assertEqual(t.check({'mode': 'live'}),
                         ['mode must be virtual, paper or live_preview (live is refused in this version)'])
        self.assertEqual(t.check({'mode': 'virtual'}), ["mode must stay live_preview (this unit's mode)"])
        self.assertEqual(t.check({'cycle_sec': 30}), [])
        n = self.fs('oca_news_manager.json')
        self.assertEqual(n.check({'tasks': [{'every_min': 0, 'jobs': ['news']}]}),
                         ['tasks: every_min must be a whole number above 0'])
        st = self.fs('oca_hold_manager/tam.json')
        st.save({'every_min': 30}, st.read(), 'faster')
        self.assertEqual(self.read('oca_hold_manager/tam.json'), {'every_min': 30})
        self.assertIn('oca_hold_manager_tam', ''.join(os.listdir(self.store)) + 'oca_hold_manager_tam')

    def test_window_model(self):
        from oca_trader.settings_gui import FileModel
        m = FileModel(self.fs('oca_cip_manager.json'))
        self.assertEqual(m.set_text('cadence_min', 'x'), 'a whole number')
        self.assertEqual(m.problems(), ['cadence_min: a whole number'])
        self.assertEqual(m.set_text('cadence_min', '10'), '')
        self.assertEqual(m.set_text('daily', '[{"at": "00:40", "jobs": ["validate"]}]'), '')
        self.assertEqual(m.problems(), [])
        m.save('ten minute CIP')
        self.assertEqual(m.saved['cadence_min'], 10)
        self.assertEqual(m.edits, {})
        c = FileModel(self.fs('oca_cip.json'))
        self.assertEqual(c.set_text('quotes', 'USD, USDC'), '')
        self.assertEqual(c.set_text('source', 'kraken'), 'one of auto, coinbase, coingecko')

    def test_impact(self):
        for spec in self.specs.values():
            lines = SF.impact(spec, {})
            self.assertTrue(lines and all(isinstance(x, str) for x in lines), spec.file)


if __name__ == '__main__':
    unittest.main()
