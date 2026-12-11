# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The job environment allowlist (review 11/21 step 6): secrets that reached the manager never reach a job."""
import unittest

from oca_managers import manager


class JobEnvTest(unittest.TestCase):
    def test_allowlist(self):
        env = {'PATH': '/bin', 'HOME': '/h', 'OCA_DATA': '/d', 'OCAvar': '/v', 'LC_ALL': 'C', 'DRSECRETS_DIR': '/s',
               'WEBULL_LIVE_APP_SECRET': 'x', 'GITHUB_PERSONAL_ACCESS_TOKEN': 'y', 'GEMINI_API_KEY': 'z',
               'COINBASE_TRADE_API_SECRET': 'k', 'RANDOM_THING': '1'}
        out = manager.job_env(env)
        self.assertEqual(sorted(out), ['DRSECRETS_DIR', 'HOME', 'LC_ALL', 'OCA_DATA', 'OCAvar', 'PATH'])

    def test_keep_extra(self):
        out = manager.job_env({'OCA_ENV_KEEP': 'RANDOM_THING', 'RANDOM_THING': '1', 'OTHER': '2'})
        self.assertEqual(out.get('RANDOM_THING'), '1')
        self.assertNotIn('OTHER', out)


if __name__ == '__main__':
    unittest.main()
