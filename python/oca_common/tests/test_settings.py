# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import json
import os
import tempfile
import unittest

from oca_common import settings


class SettingsTest(unittest.TestCase):
    def test_load_save(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 'etc', 's.json')
            defaults = {'flatten_time': '23:55', 'weekend_size': 0.5}
            self.assertEqual(settings.load(path, defaults), defaults)
            settings.save(path, {'weekend_size': 0.25, 'new_key': 1})
            got = settings.load(path, defaults)
            self.assertEqual(got, {'flatten_time': '23:55', 'weekend_size': 0.25, 'new_key': 1})
            self.assertEqual(defaults['weekend_size'], 0.5)
            self.assertEqual(os.listdir(os.path.dirname(path)), ['s.json'])

    def test_not_an_object(self):
        with tempfile.TemporaryDirectory() as d:
            path = os.path.join(d, 's.json')
            with open(path, 'w') as f:
                json.dump([1], f)
            with self.assertRaises(ValueError):
                settings.load(path)


if __name__ == '__main__':
    unittest.main()
