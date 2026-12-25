# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The 12/21 research inputs of the AI cores (oca_prod cf1c580's twin): the web search switch, the core's own learning
lines, the experiments log path, the closed AI shorts' entry reason in the shared lessons and the ET to UTC plan time.
agent_parity.py (oca_prod automate/tests) checks the inputs byte for byte against the C++ twin."""
import json
import os
import tempfile
import unittest

from oca_cores import agent as A


class ResearchTest(unittest.TestCase):
    def test_web_search_switch(self):
        off = A.claude_argv(A.agent_config({'agent': {}}), 'P', '/f', 'c.json', 'd.json', claude='claude')
        on = A.claude_argv(A.agent_config({'agent': {'web_search': True}}), 'P', '/f', 'c.json', 'd.json', claude='claude')
        self.assertIn('WebSearch', off[off.index('--disallowedTools'):])
        self.assertIn('WebSearch', on[on.index('--allowedTools'):on.index('--disallowedTools')])
        self.assertNotIn('WebSearch', on[on.index('--disallowedTools'):])
        self.assertFalse(A.agent_config({'agent': {'web_search': 'yes'}})['web_search'])

    def test_own_learning(self):
        with tempfile.TemporaryDirectory() as main:
            os.makedirs(os.path.dirname(A.lessons_path(main)))
            open(A.lessons_path(main), 'w').write(
                ''.join('{"core":"%s","n":%d}\n' % ('ai' if i % 2 else 'other', i) for i in range(10)))
            self.assertEqual(A.own_learning(main, 'ai', 2), '{"core":"ai","n":7}\n{"core":"ai","n":9}\n')
            self.assertEqual(A.own_learning(main, 'nobody', 5), '')
        self.assertTrue(A.experiments_path('/r').endswith('/r/agent/experiments.jsonl'))

    def test_et_plan_time_to_utc(self):
        self.assertEqual(A._et_text_to_utc_text('2026-12-09T12:00:00'), '2026-12-09T17:00:00Z')
        self.assertEqual(A._et_text_to_utc_text('2026-07-01T12:00:00'), '2026-07-01T16:00:00Z')
        self.assertEqual(A._et_text_to_utc_text('x'), '')

    def test_short_outcome_reason(self):
        with tempfile.TemporaryDirectory() as main:
            d = A.short_book_dir(main)
            os.makedirs(d)
            open(os.path.join(d, '2026-12-21.jsonl'), 'w').write(json.dumps(
                {'time': '2026-12-21T10:00:00', 'event': 'closed', 'setup': 'ai_short', 'product': 'ETH-USD',
                 'entry': 3000, 'price': 2900, 'net': 30.5, 'how': 'target', 'opened': '2026-12-21T09:00:00',
                 'reason': 'r' * 500}) + '\n')
            self.assertEqual(A.record_short_outcomes(main, main, 'public', '2026-12-21T10:05:00'), 1)
            rec = json.loads(open(A.lessons_path(main)).read().splitlines()[0])
            self.assertEqual((len(rec['entry_reason']), rec['opened'], rec['closed']),
                             (400, '2026-12-21T09:00:00', '2026-12-21T10:00:00'))


if __name__ == '__main__':
    unittest.main()
