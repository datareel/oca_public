# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import os
import unittest

from oca_common import paths


class PathsTest(unittest.TestCase):
    def test_default_root(self):
        self.assertEqual(paths.data_root({}), os.path.join(os.path.expanduser('~'), 'oca_data'))

    def test_oca_data_wins_over_ocadata(self):
        self.assertEqual(paths.data_root({'OCA_DATA': '/x/a', 'OCAdata': '/x/b'}), '/x/a')
        self.assertEqual(paths.data_root({'OCAdata': '/x/b'}), '/x/b')

    def test_folders(self):
        env = {'OCA_DATA': '/x/d', 'OCAvar': '/y/var'}
        self.assertEqual(paths.folder('etc', env), '/x/d/etc')
        self.assertEqual(paths.folder('var', env), '/y/var')
        self.assertEqual(paths.db('learn', env), '/x/d/db/learn')
        with self.assertRaises(KeyError):
            paths.folder('nope', env)

    def test_node_and_core(self):
        self.assertEqual(paths.node({'OCA_NODE': 'n1'}), 'n1')
        self.assertTrue(paths.node({}))
        self.assertEqual(paths.core({}), '')


if __name__ == '__main__':
    unittest.main()
