# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Human controls (human.py): the controls file (today only, cleaned, size factor bounds) and the command checks.
The trader's use of them (pause, block, size factor, cancel buys, sell now, cancel order, raise stop) is replayed
against oca_prod's C++ trader by automate/tests/manual_parity.py there (human files dropped in at their times)."""

import datetime
import json
import tempfile
import unittest
from pathlib import Path

from oca_trader import human


class HumanTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.mode_dir = Path(self.tmp.name)
        (self.mode_dir / 'human' / 'commands').mkdir(parents=True)

    def tearDown(self):
        self.tmp.cleanup()

    def controls(self, doc):
        (self.mode_dir / 'human' / 'controls.json').write_text(json.dumps(doc) if not isinstance(doc, str) else doc)
        return human.load_controls(self.mode_dir, '2026-11-20')

    def test_controls(self):
        self.assertEqual(human.load_controls(self.mode_dir, '2026-11-20'), {'pause': None, 'coins': {}})
        c = self.controls({'day': '2026-11-20', 'pause_entries': {'all': True, 'reason': 'news'},
                           'coins': {'PEPE-USD': {'block': True, 'reason': 'too thin'}, 'SKY-USD': {'size_factor': 0.05},
                                     'ZEC-USD': {'size_factor': 3}, 'BAD': 'x'}})
        self.assertEqual(c, {'pause': 'news', 'coins': {'PEPE-USD': {'block': 'too thin', 'size_factor': 1.0},
                                                        'SKY-USD': {'block': None, 'size_factor': 0.1}}})
        self.assertEqual(self.controls({'day': '2026-11-19', 'pause_entries': {'all': True}})['pause'], None)
        self.assertIsNone(self.controls('{torn'))          # the trader keeps the day's last good controls

    def test_commands(self):
        now = datetime.datetime(2026, 11, 20, 15, 0)
        d = self.mode_dir / 'human' / 'commands'
        (d / 'h1aaaa.json').write_text(json.dumps({'action': 'sell_now', 'coin': 'PEPE-USD', 'time': '2026-11-20T14:55:00'}))
        (d / 'h2bbbb.json').write_text('{torn')
        (d / 'notacommand.json').write_text('{}')
        cmds = human.commands(self.mode_dir)
        self.assertEqual([c[0] for c in cmds], ['h1aaaa', 'h2bbbb'])
        self.assertEqual(human.command_problem(cmds[0][1], now), '')
        self.assertEqual(human.command_problem(cmds[1][1], now), 'unreadable')
        self.assertEqual(human.command_problem({'action': 'buy', 'time': '2026-11-20T14:55:00'}, now), "unknown action 'buy'")
        self.assertEqual(human.command_problem({'action': 'sell_now', 'time': '2026-11-20T14:40:00'}, now), 'expired')
        self.assertEqual(human.command_problem({'action': 'sell_now', 'time': '2026-11-19T14:59:00'}, now), 'expired')
        self.assertEqual(human.command_problem({'action': 'sell_now'}, now), 'no time')


if __name__ == '__main__':
    unittest.main()
