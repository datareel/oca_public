# Copyright (c) 2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.

"""oca_keys (port of oca_prod cpp/oca_keys/keys_test.cpp): scratch EPDB databases with made-up values (skipped without
epdb_auth_tool), the unlock settings, base64 / command splitting, the key source (environment first, then the store;
live keys refused). Never the person's own database."""
import os
import stat
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))

from oca_keys import key_source, unlock  # noqa: E402
from oca_keys.keystore import Auth, KeyStore, valid_name  # noqa: E402

HAVE_EPDB = KeyStore('', Auth()).tool_found()


class KeyStoreTest(unittest.TestCase):
    @unittest.skipUnless(HAVE_EPDB, 'epdb_auth_tool not installed')
    def test_password_unlock(self):
        with tempfile.TemporaryDirectory() as d:
            db = os.path.join(d, 'keys', 'oca_keys.ehd')
            ks = KeyStore(db, Auth(password='made-up-pw1'))
            self.assertTrue(ks.create().ok)
            self.assertEqual(stat.S_IMODE(os.stat(os.path.join(d, 'keys')).st_mode), 0o700)
            self.assertFalse(ks.create().ok)
            r, names = ks.list()
            self.assertTrue(r.ok)
            self.assertEqual(names, [])
            self.assertTrue(ks.set('coinbase', [('username', 'MADE-UP-ID'), ('password', 'made\\up\tsecret=x')]).ok)
            self.assertTrue(ks.set('anthropic', [('password', 'MADE-UP-2')]).ok)
            self.assertEqual(ks.list()[1], ['anthropic', 'coinbase'])
            self.assertEqual(ks.get('coinbase', 'password')[1].rstrip('\n'), 'made\\up\tsecret=x')
            self.assertTrue(ks.set('coinbase', [('password', 'MADE-UP-NEW')]).ok)
            self.assertEqual(ks.get('coinbase', 'username')[1].rstrip('\n'), 'MADE-UP-ID')
            r, v = ks.get('gemini', 'password')
            self.assertEqual((r.ok, r.code, v), (False, 3, ''))
            self.assertFalse(ks.set('bad name', [('password', 'x')]).ok)
            self.assertFalse(ks.set('x', [('bogus', 'x')]).ok)
            w = KeyStore(db, Auth(password='wrong-pw-01')).list()[0]
            self.assertEqual((w.ok, w.code), (False, 2))
            self.assertNotIn('wrong-pw-01', w.error)
            self.assertTrue(ks.remove('anthropic').ok)
            r, info = ks.info()
            self.assertTrue(r.ok)
            self.assertIn('"records": 1', info)
            self.assertNotIn('MADE-UP', info)

    def test_names(self):
        self.assertTrue(valid_name('coinbase/view'))
        self.assertFalse(valid_name('-rf'))
        self.assertFalse(valid_name(''))
        self.assertEqual(key_source.record_for('COINBASE_API_KEY'), ('coinbase', 'username'))
        self.assertEqual(key_source.record_for('COINBASE_API_SECRET'), ('coinbase', 'password'))
        self.assertEqual(key_source.record_for('COINBASE_TRADE_API_KEY'), ('coinbase-trade', 'username'))
        self.assertEqual(key_source.record_for('COINBASE_TRADE_API_SECRET'), ('coinbase-trade', 'password'))
        self.assertEqual(key_source.record_for('ANTHROPIC_API_KEY'), ('anthropic', 'password'))
        self.assertEqual(key_source.record_for('MY_MODEL_TOKEN'), ('my_model', 'password'))
        for live in ('COINBASE_LIVE_SECRET', 'COINBASE_TRADE_API_KEY', 'OCA_TRADING_KEY', 'my_broker_key'):
            self.assertTrue(key_source.is_live_key_name(live))
        self.assertFalse(key_source.is_live_key_name('COINBASE_API_KEY'))
        # live_key, the broker code's entry point, reads a live broker key; data / model lookups still refuse it
        os.environ['COINBASE_LIVE_SECRET'] = 'made-up\n'
        try:
            self.assertEqual(key_source.live_key('COINBASE_LIVE_SECRET'), ('made-up', ''))
            self.assertEqual(key_source.secret('COINBASE_LIVE_SECRET')[0], '')
        finally:
            del os.environ['COINBASE_LIVE_SECRET']


class KeySourceTest(unittest.TestCase):
    def setUp(self):
        self.saved = {k: os.environ.get(k) for k in ('OCA_KEYS_DB', 'OCA_KEYS_KEY_FILE', 'OCA_TEST_SRC_API_KEY',
                                                     'COINBASE_API_KEY', 'COINBASE_API_SECRET', 'OCA_KEYS_PASSWORD_FILE',
                                                     'OCA_KEYS_RSA', 'OCA_KEYS_SMARTCARD')}
        for k in self.saved:
            os.environ.pop(k, None)
        key_source.reset_key_source()

    def tearDown(self):
        for k, v in self.saved.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
        key_source.reset_key_source()

    def test_source(self):
        with tempfile.TemporaryDirectory() as d:
            os.environ['OCA_KEYS_DB'] = os.path.join(d, 'none.ehd')
            v, why = key_source.secret('OCA_TEST_SRC_API_KEY')
            self.assertEqual(v, '')
            self.assertIn('no keys database', why)
            os.environ['OCA_TEST_SRC_API_KEY'] = 'from-env\n'
            self.assertEqual(key_source.secret('OCA_TEST_SRC_API_KEY'), ('from-env', ''))
            os.environ['COINBASE_LIVE_SECRET'] = 'x'
            try:
                v, why = key_source.secret('COINBASE_LIVE_SECRET')
                self.assertEqual(v, '')
                self.assertIn('live trading key', why)
            finally:
                del os.environ['COINBASE_LIVE_SECRET']
            if not HAVE_EPDB:
                return
            kf = os.path.join(d, 'secret', 'oca_keys.key')
            db = os.path.join(d, 'keys', 'oca_keys.ehd')
            ks = KeyStore(db, Auth(method='key_file', file=kf))
            self.assertTrue(ks.create().ok)
            self.assertTrue(ks.set('oca_test_src', [('password', 'MADE-UP-FROM-STORE')]).ok)
            self.assertTrue(ks.set('coinbase', [('username', 'MADE-UP-ID'), ('password', 'MADE-UP-SECRET')]).ok)
            os.environ['OCA_KEYS_DB'] = db
            os.environ['OCA_KEYS_KEY_FILE'] = kf
            key_source.reset_key_source()
            self.assertEqual(key_source.secret('OCA_TEST_SRC_API_KEY')[0], 'from-env')   # the environment wins
            del os.environ['OCA_TEST_SRC_API_KEY']
            self.assertEqual(key_source.secret('OCA_TEST_SRC_API_KEY')[0], 'MADE-UP-FROM-STORE')
            self.assertEqual(key_source.secret('COINBASE_API_KEY')[0], 'MADE-UP-ID')
            self.assertEqual(key_source.secret('COINBASE_API_SECRET')[0], 'MADE-UP-SECRET')
            v, why = key_source.secret('GEMINI_API_KEY')
            self.assertEqual(v, '')
            self.assertIn('oca_keys set gemini', why)
            os.environ['OCA_KEYS_KEY_FILE'] = os.path.join(d, 'no.key')
            key_source.reset_key_source()
            v, why = key_source.secret('OCA_TEST_SRC_API_KEY')
            self.assertEqual(v, '')
            self.assertTrue(why and 'MADE-UP' not in why)
            del os.environ['OCA_KEYS_KEY_FILE']
            key_source.reset_key_source()
            v, why = key_source.secret('OCA_TEST_SRC_API_KEY')
            self.assertIn('locked', why)


class UnlockTest(unittest.TestCase):
    def test_settings(self):
        self.assertEqual(unlock.split_command('pass show "oca_keys" \'a b\' x;y'), ['pass', 'show', 'oca_keys', 'a b', 'x;y'])
        c = unlock.new_config()
        c['provider'] = 'aws'
        self.assertIn('--key-id', unlock.check(c))
        c['key'] = 'alias/oca'
        self.assertEqual(unlock.check(c), '')
        c = unlock.new_config()
        c.update(provider='gcp', key='my-key')
        self.assertNotEqual(unlock.check(c), '')
        c['key'] = 'projects/p/locations/global/keyRings/r/cryptoKeys/k'
        self.assertEqual(unlock.check(c), '')
        c = unlock.new_config()
        c.update(provider='azure', vault_name='v')
        self.assertNotEqual(unlock.check(c), '')
        c['provider'] = 'smoke-signals'
        self.assertNotEqual(unlock.check(c), '')
        self.assertEqual(len(unlock.PROVIDERS), 5)
        with tempfile.TemporaryDirectory() as d:
            self.assertEqual(unlock.load(d), (None, ''))
            v = unlock.new_config()
            v.update(provider='vault', path='secret/oca/keys')
            self.assertEqual(unlock.save(d, v), '')
            r, err = unlock.load(d)
            self.assertEqual((r['provider'], r['path'], err), ('vault', 'secret/oca/keys', ''))
            self.assertEqual(stat.S_IMODE(os.stat(unlock.config_path(d)).st_mode), 0o600)


if __name__ == '__main__':
    unittest.main()
