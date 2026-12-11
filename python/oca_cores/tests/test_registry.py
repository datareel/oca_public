# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import json
import os
import tempfile
import unittest

from oca_apis.brokers import registry as brokers
from oca_common import clock
from oca_cores import registry as reg


def et(y, mo, d, h, mi):
    return datetime.datetime(y, mo, d, h, mi, tzinfo=clock.ET)


class RegistryTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.main = self.tmp.name
        self.env = {'OCA_DATA': self.main}

    def tearDown(self):
        self.tmp.cleanup()

    def test_default_is_public_production(self):
        name, root, m = reg.resolve(env=self.env)
        self.assertEqual((name, root, m['role'], m['run_mode']), ('public', self.main, 'production', 'virtual'))
        self.assertEqual(reg.env(env_in=self.env), {})

    def test_init_and_env(self):
        root = reg.init(self.main, 'dev1', owner='owner1', node='n1')
        self.assertEqual(root, os.path.join(self.main, 'cores', 'dev1'))
        e = reg.env('dev1', self.env)
        self.assertEqual(e['OCA_DATA'], root)
        self.assertEqual(e['OCAtrading'], os.path.join(root, 'trading'))
        self.assertEqual(e['OCA_CORE_MAIN_DATA'], self.main)
        # resolving again from inside the core gives the same root (no nesting)
        self.assertEqual(reg.env('dev1', e)['OCA_DATA'], root)
        self.assertEqual(reg.resolve(env=dict(self.env, OCA_CORE='dev1'))[0], 'dev1')
        with self.assertRaises(reg.CoreError):
            reg.init(self.main, 'dev1')
        with self.assertRaises(reg.CoreError):
            reg.init(self.main, 'Bad Name')

    def write_manifest(self, name, **kw):
        path = os.path.join(self.main, 'cores', name, 'core.json')
        with open(path) as f:
            m = json.load(f)
        m.update(kw)
        with open(path, 'w') as f:
            json.dump(m, f)

    def test_dev_refuses_paper_and_live(self):
        reg.init(self.main, 'dev1')
        for mode in ('paper', 'live'):
            self.write_manifest('dev1', run_mode=mode)
            with self.assertRaises(reg.CoreError):
                reg.resolve('dev1', self.env)
        self.write_manifest('dev1', run_mode='replay')
        self.assertEqual(reg.resolve('dev1', self.env)[2]['run_mode'], 'replay')

    def test_production_paper_refused_in_dev_repo(self):
        os.makedirs(os.path.join(self.main, 'cores', 'public'))
        with open(os.path.join(self.main, 'cores', 'public', 'core.json'), 'w') as f:
            json.dump({'run_mode': 'live'}, f)
        with self.assertRaises(reg.CoreError):
            reg.resolve(env=self.env)

    def test_bad_manifests(self):
        reg.init(self.main, 'dev1')
        for kw in ({'surprise': 1}, {'api': 'kraken'}, {'models': ['sip']}, {'stages': {'cip': {'nope': {}}}},
                   {'lists': {'short_top': 5}}, {'data_mode': 'mirror'}, {'cip_settings': '--candidates 3'}):
            self.write_manifest('dev1', **kw)
            with self.subTest(kw=kw):
                with self.assertRaises(reg.CoreError):
                    reg.resolve('dev1', self.env)
            reg.init  # keep the file for the next case
            self.write_manifest('dev1', **{k: reg.MANIFEST_DEFAULTS.get(k) for k in kw if k in reg.MANIFEST_DEFAULTS})
            path = os.path.join(self.main, 'cores', 'dev1', 'core.json')
            with open(path) as f:
                m = json.load(f)
            m.pop('surprise', None)
            with open(path, 'w') as f:
                json.dump(m, f)

    def test_bad_registry(self):
        os.makedirs(os.path.join(self.main, 'cores'))
        with open(reg.registry_path(self.main), 'w') as f:
            json.dump({'production': 'ghost', 'cores': {'public': {}}}, f)
        with self.assertRaises(reg.CoreError):
            reg.load_registry(self.main)

    def test_promotion_window_and_positions(self):
        reg.init(self.main, 'dev1')
        with self.assertRaises(reg.CoreError):
            reg.set_production(self.main, 'dev1', et(2026, 11, 18, 14, 0))
        led = os.path.join(self.main, 'trading', 'coinbase', 'paper')
        os.makedirs(led)
        with open(os.path.join(led, '2026-11-18.jsonl'), 'w') as f:
            f.write(json.dumps({'product_id': 'BTC-USD', 'open': True}) + '\n')
        with self.assertRaises(reg.CoreError) as cm:
            reg.set_production(self.main, 'dev1', et(2026, 11, 19, 0, 10))
        self.assertIn('BTC-USD', str(cm.exception))
        with open(os.path.join(led, '2026-11-18.jsonl'), 'a') as f:
            f.write(json.dumps({'product_id': 'BTC-USD', 'open': False}) + '\n')
        reg.set_production(self.main, 'dev1', et(2026, 11, 18, 23, 58))
        self.assertEqual(reg.load_registry(self.main)['production'], 'dev1')
        reg.set_production(self.main, 'public', et(2026, 11, 18, 14, 0), force=True)
        self.assertEqual(reg.load_registry(self.main)['production'], 'public')

    def test_names_match_brokers(self):
        self.assertEqual(reg.API_NAMES, brokers.API_NAMES)


if __name__ == '__main__':
    unittest.main()
