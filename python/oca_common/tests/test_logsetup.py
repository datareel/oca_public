# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import os
import tempfile
import unittest

from oca_common import logsetup


class LogTest(unittest.TestCase):
    def test_file(self):
        with tempfile.TemporaryDirectory() as d:
            env = {'OCA_DATA': d, 'OCA_NODE': 'testnode'}
            log = logsetup.setup('oca_test', 'oca_test.log', env=env)
            log.info('hello')
            for h in log.handlers:
                h.flush()
                h.close()
            with open(os.path.join(d, 'logs', 'oca_test.log')) as f:
                line = f.read()
            self.assertIn('testnode oca_test INFO hello', line)


if __name__ == '__main__':
    unittest.main()
