# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import io
import os
import subprocess
import tempfile
import unittest
import urllib.error

from oca_apis import http, keys


class Resp(io.BytesIO):
    def __enter__(self):
        return self

    def __exit__(self, *a):
        return False


def opener_of(results):
    calls = []

    def op(req, timeout=None):
        calls.append(req.full_url)
        r = results.pop(0)
        if isinstance(r, Exception):
            raise r
        return Resp(r)
    return op, calls


def herr(code):
    return urllib.error.HTTPError('https://x.test/a', code, 'e', {}, None)


class HttpTest(unittest.TestCase):
    def test_ok_and_params(self):
        op, calls = opener_of([b'{"a": 1}'])
        self.assertEqual(http.get_json('https://x.test/a', {'k': 'v'}, opener=op, sleep=lambda s: None), {'a': 1})
        self.assertEqual(calls, ['https://x.test/a?k=v'])

    def test_retries_429_then_ok(self):
        op, calls = opener_of([herr(429), herr(503), b'[1]'])
        waits = []
        self.assertEqual(http.get_json('https://x.test/a', opener=op, sleep=waits.append), [1])
        self.assertEqual(waits, [2.0, 4.0])

    def test_404_no_retry_and_no_url_in_error(self):
        op, calls = opener_of([herr(404), b'{}'])
        with self.assertRaises(http.HttpError) as cm:
            http.get_json('https://x.test/a', {'secret': 'zzz'}, opener=op, sleep=lambda s: None)
        self.assertEqual((cm.exception.kind, cm.exception.status, len(calls)), ('client', 404, 1))
        self.assertNotIn('zzz', str(cm.exception))

    def test_rate_limit_kind(self):
        op, _ = opener_of([herr(429)] * 3)
        with self.assertRaises(http.HttpError) as cm:
            http.get_json('https://x.test/a', opener=op, sleep=lambda s: None)
        self.assertEqual(cm.exception.kind, 'rate_limit')

    def test_bad_json(self):
        op, _ = opener_of([b'not json'])
        with self.assertRaises(http.HttpError) as cm:
            http.get_json('https://x.test/a', opener=op, sleep=lambda s: None)
        self.assertEqual(cm.exception.kind, 'parse')

    def test_rate_budget(self):
        t = [0.0]
        slept = []

        def sleep(s):
            slept.append(s)
            t[0] += s
        b = http.RateBudget(2, burst=2, clock=lambda: t[0], sleep=sleep)
        self.assertEqual([b.take(), b.take()], [0.0, 0.0])
        self.assertAlmostEqual(b.take(), 0.5)
        self.assertAlmostEqual(b.take(), 0.5)


class KeysTest(unittest.TestCase):
    def test_env_first(self):
        env = {'COINBASE_API_KEY': 'k', 'COINBASE_API_SECRET': 'a\\nb'}
        self.assertEqual(keys.load_json_key('coinbase', env=env), ('k', 'a\nb'))

    def test_none(self):
        self.assertEqual(keys.load_json_key('coinbase', env={}), (None, None))
        self.assertIsNone(keys.load_token('coingecko', env={}))

    def test_no_plain_text_files(self):
        # the owner 11/19: keys only from the EPDB database (through the environment), never a key file
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'k')
            with open(path, 'w') as f:
                f.write('tok\n')
            os.chmod(path, 0o600)
            self.assertIsNone(keys.load_token('coingecko', env={'COINGECKO_KEY_FILE': path}))
            self.assertEqual(keys.load_json_key('coinbase', env={'COINBASE_KEY_FILE': path}), (None, None))

    def test_groups_match_drsecrets_map(self):
        out = subprocess.run([keys.DRSECRETS, 'groups'], stdout=subprocess.PIPE, universal_newlines=True,
                             env=dict(os.environ, DRSECRETS_DIR='/nonexistent')).stdout.split('\n')
        rows = sorted(tuple(l.split(None, 3)) for l in out if l.strip())
        want = sorted((g, v, str(n), r) for g, f in keys.GROUPS.items() for v, n, r in f)
        self.assertEqual(rows, want)

    def test_status_names_only(self):
        class R:
            returncode, stderr = 0, ''
            stdout = ('crypto-news CRYPTOPANIC_API_KEY 3 crypto-news/cryptopanic set\n'
                      'crypto-news CRYPTOCOMPARE_API_KEY 3 crypto-news/cryptocompare missing\n')
        rows, err = keys.status(env={'CRYPTOPANIC_API_KEY': 'x'}, runner=lambda argv: R)
        got = {r[1]: (r[3], r[4]) for r in rows}
        self.assertEqual((err, got['CRYPTOPANIC_API_KEY'], got['CRYPTOCOMPARE_API_KEY']), ('', ('yes', 'yes'), ('no', 'no')))

        class Bad:
            returncode, stdout, stderr = 1, '', 'drsecrets: locked\n'
        rows, err = keys.status(env={}, runner=lambda argv: Bad)
        self.assertEqual((err, rows[0][3]), ('drsecrets: locked', '?'))

    def test_set_key_value_on_stdin_only(self):
        with tempfile.TemporaryDirectory() as d:
            c = os.path.join(d, 'drsecrets.conf')
            with open(c, 'w') as f:
                f.write('DRSECRETS_KEY_SOURCE=master\nDRSECRETS_MASTER_KEY=%s/m.key\nDRSECRETS_DB=%s/db.ehd\n' % (d, d))
            calls = []

            class R:
                def __init__(self, rc):
                    self.returncode, self.stdout = rc, ''

            def run(argv, data):
                calls.append((argv, data))
                return R(1 if '--update-record=crypto-news/cryptopanic' in argv else 0)
            log = []
            rc = keys.set_key('CRYPTOPANIC_API_KEY', prompt=lambda p: 'SECRET1', runner=run, conf_path=c, log=log.append)
            self.assertEqual(rc, 0)
            self.assertEqual([a[-3] for a, _ in calls], ['--update-record=crypto-news/cryptopanic',
                                                        '--add-record=crypto-news/cryptopanic'])
            self.assertTrue(all('--dry-run' in a and not any('SECRET1' in x for x in a) for a, _ in calls))
            self.assertEqual(calls[1][1], 'title=crypto-news/cryptopanic\npassword=SECRET1\n')
            self.assertFalse(any('SECRET1' in l for l in log))
            self.assertEqual(keys.set_key('COINBASE_API_KEY', prompt=lambda p: 'x', runner=run, conf_path=c,
                                          log=log.append), 1)             # a two-variable record
            self.assertEqual(keys.set_key('NOPE', runner=run, conf_path=c, log=log.append), 1)


if __name__ == '__main__':
    unittest.main()
