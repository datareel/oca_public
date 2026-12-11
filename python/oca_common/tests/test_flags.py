# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import os
import tempfile
import unittest

from oca_common import flags


class FlagsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.env = {'OCA_DATA': self.tmp.name}
        self.f = os.path.join(self.tmp.name, 'flags')

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, name, text):
        path = os.path.join(self.f, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        open(path, 'w').write(text)

    def test_no_flags_allow_everything(self):
        self.assertTrue(flags.may_download(self.env))
        self.assertTrue(flags.may_write('screeners', self.env))
        self.assertTrue(flags.db_writable('news', self.env))
        self.assertTrue(flags.site_ok('public', self.env))
        flags.log('x', 'y', 'go', env=self.env)
        self.assertFalse(os.path.exists(self.f))                    # no flags folder: no log either

    def test_flags(self):
        self.write('primary_download', '# who downloads\noca_prod oca_public\n')
        self.write('writers/screeners', 'oca_prod\n')
        self.write('dev_databases', '# dev\nreadonly\nstandalone patterns\n')
        os.makedirs(os.path.join(self.tmp.name, 'website'))
        open(os.path.join(self.tmp.name, 'website', 'public.updaters'), 'w').write('oca_prod open_crypto\n')
        self.assertEqual(flags.primary_download(self.env), 'oca_prod')    # the first name only
        self.assertFalse(flags.may_download(self.env))
        self.assertFalse(flags.may_write('screeners', self.env))
        self.assertTrue(flags.may_write('trading', self.env))             # no flag for that folder
        self.assertFalse(flags.db_writable('news', self.env))
        self.assertTrue(flags.db_writable('patterns', self.env))
        self.assertFalse(flags.site_ok('public', self.env))
        flags.log('oca_news fetch', 'download', 'skipped', 'x', self.env)
        self.assertIn('oca_public oca_news fetch download skipped', open(os.path.join(self.f, 'data_updates.log')).read())

    def test_core_uses_the_main_root(self):
        env = {'OCA_DATA': '/x/cores/dev', 'OCA_CORE_MAIN_DATA': self.tmp.name}
        self.write('primary_download', 'oca_prod\n')
        self.assertFalse(flags.may_download(env))


if __name__ == '__main__':
    unittest.main()
