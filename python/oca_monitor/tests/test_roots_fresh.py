# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""12/23 (owner: a core added with no restart): the windows' core pickers follow new cores and core.json labels
(oca_prod cpp/ocamon roots_fresh_test.cpp's twin)."""
import json
import os
import tempfile
import unittest

from oca_monitor import common


def core(main, name, mode='virtual'):
    os.makedirs(os.path.join(main, 'cores', name), exist_ok=True)
    json.dump({'name': name, 'run_mode': mode}, open(os.path.join(main, 'cores', name, 'core.json'), 'w'))


class RootsFreshTest(unittest.TestCase):
    def test_new_core_and_label(self):
        with tempfile.TemporaryDirectory() as main:
            core(main, 'dev')
            roots = common.data_roots(main)
            self.assertEqual([r.name for r in roots], ['public', 'dev'])
            self.assertEqual(common.refresh_roots(roots, main), [])
            core(main, 'alpha')                 # sorts first, but appended: the indexes in use never move
            core(main, 'dev', 'replay')
            ch = common.refresh_roots(roots, main)
            self.assertEqual([r.name for r in roots], ['public', 'dev', 'alpha'])
            self.assertEqual(ch, [(None, 'dev core alpha (virtual)'), ('dev core dev (virtual)', 'dev core dev (replay)')])
            os.remove(os.path.join(main, 'cores', 'alpha', 'core.json'))
            common.refresh_roots(roots, main)
            self.assertEqual([r.name for r in roots], ['public', 'dev', 'alpha'])   # stays until the window closes


if __name__ == '__main__':
    unittest.main()
