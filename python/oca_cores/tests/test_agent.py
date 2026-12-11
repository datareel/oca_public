# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import json
import os
import tempfile
import time
import unittest

from oca_cores import agent as A


class AgentTest(unittest.TestCase):
    def test_check(self):
        ctx = {'day': '2026-11-24', 'picks': [{'Product': 'AAA-USD'}, {'Product': 'BBB-USD'}]}
        ok = {'schema': 'pick_review/1', 'day': '2026-11-24', 'keep': ['AAA-USD'],
              'drop': [{'product': 'BBB-USD', 'reason': 'thin'}], 'reason': 'winter'}
        self.assertEqual(A.check(ok, ctx), ('applied', 'winter', {'BBB-USD': 'thin'}))
        self.assertEqual(A.check(dict(ok, schema='x'), ctx)[0], 'refused')
        self.assertEqual(A.check(dict(ok, drop=[{'product': 'ZZZ-USD'}]), ctx)[1], 'ZZZ-USD is not on the list')
        self.assertEqual(A.check(None, ctx)[0], 'refused')

    def test_trade_plan(self):
        ctx = {'day': '2026-11-25', 'picks': [{'Product': 'AAA-USD'}], 'candidates': [{'Product': 'BBB-USD'}]}
        plan = {'schema': 'trade_plan/1', 'day': '2026-11-25', 'side': 'long', 'reason': 'r', 'entries': [
            {'product': 'aaa-usd', 'buy': 10, 'stop': 9.5, 'target': 11, 'reason': 'ok'},
            {'product': 'BBB-USD', 'buy': 10, 'stop': 10.5, 'target': 11},
            {'product': 'ZZZ-USD', 'buy': 1, 'stop': 0.9, 'target': 1.2},
            {'product': 'AAA-USD', 'buy': 10, 'stop': 9, 'target': 12}]}
        st, why, entries, notes = A.check_trade_plan(plan, ctx)
        self.assertEqual((st, [e['product'] for e in entries]), ('applied', ['AAA-USD']))
        self.assertEqual(notes, ['BBB-USD left out: needs stop < buy < target',
                                 'ZZZ-USD left out: not on the picks or the candidates', 'AAA-USD listed twice, the first kept'])
        self.assertEqual(A.check_trade_plan(dict(plan, schema='x'), ctx)[0], 'refused')
        self.assertEqual(A.check_trade_plan(dict(plan, entries=[]), ctx)[:3], ('applied', 'r', []))

    def test_plan_rows_kill_cost_windows(self):
        with tempfile.TemporaryDirectory() as root:
            d = A.folder(root, '2026-11-25')
            os.makedirs(d)
            open(os.path.join(d, 'decisions.jsonl'), 'w').write(json.dumps(
                {'point': 'trade_plan', 'status': 'applied', 'time': '2026-11-25T09:40:00',
                 'entries': [{'product': 'AAA-USD', 'buy': 10.0, 'stop': 9.5, 'target': 11.0, 'reason': 'x'}]}) + '\n')
            cfg = A.agent_config({'agent': {'enabled': True, 'own_trades': True}})
            rows = A.plan_rows(root, '2026-11-25', cfg, [{'Product': 'AAA-USD', 'Volume_Rank': 3, 'Buy_Start': 9}])
            self.assertEqual((rows[0]['Model'], rows[0]['Buy_Start'], rows[0]['Volume_Rank'], rows[0]['Reward_Risk']),
                             ('ai_trader', 10.0, 3, 2.0))
            self.assertEqual(A.plan_rows(root, '2026-11-25', dict(cfg, enabled=False), []), [])
            open(A.kill_path(root), 'w').write('too costly\n')
            self.assertEqual(A.killed(root), 'killed: too costly')
            self.assertEqual(A.plan_rows(root, '2026-11-25', cfg, []), [])
            open(os.path.join(d, 'costs.jsonl'), 'w').write(json.dumps({'cost_usd': 1.5}) + '\n' + json.dumps({'cost_usd': 0.6}) + '\n')
            self.assertTrue(A.cost_cap({'max_cost_usd_per_day': 2}, d).startswith('daily AI cost cap $2 reached'))
            self.assertEqual(A.cost_cap({'max_cost_usd_per_day': 3}, d), '')
        self.assertEqual(A.outside_windows({'windows': [['09:30', '10:30']]}, '10:30'),
                         'outside the agent windows (09:30-10:30) at 10:30')
        self.assertEqual(A.stdout_cost('{"total_cost_usd": 0.12}'), 0.12)

    def test_argv_tools(self):
        a = A.claude_argv({'model': ''}, 'P', '/x/agent/d', 'c.json', 'd.json', claude='claude')
        c = A.command_argv({'command': ['ai', '--in', '{context_file}', '--out', '{decision_file}']}, 'P', '/f', 'c.json', 'd.json')
        self.assertEqual(c, ['ai', '--in', '/f/c.json', '--out', '/f/d.json'])
        self.assertIn('Read(//x/agent/d/**)', a)
        self.assertIn('Write(//x/agent/d/d.json)', a)
        self.assertIn('Bash', a[a.index('--disallowedTools'):])

    def test_decision_drops(self):
        with tempfile.TemporaryDirectory() as root:
            d = A.folder(root, '2026-11-24')
            os.makedirs(d)
            open(os.path.join(d, 'pick_review_2145.json'), 'w').write('{}')
            open(os.path.join(d, 'decisions.jsonl'), 'w').write(
                json.dumps({'status': 'applied', 'decision': 'pick_review_2145.json', 'drops': {'BBB-USD': 'x'}}) + '\n'
                + json.dumps({'status': 'refused', 'decision': 'pick_review_2150.json', 'drops': {}}) + '\n')
            self.assertEqual(A.decision_drops(root, '2026-11-24', time.time()), {'BBB-USD': 'x'})
            self.assertEqual(A.decision_drops(root, '2026-11-24', time.time() + 91 * 60), {})


    def test_feedback_parts(self):     # 11/25 (OSA 1ea5fa2 / da88a38; oca_prod agent_feedback_test.py is the full spec)
        self.assertEqual([A.list_product(x) for x in ('ddd', ' EEE-USD # x', 'not a coin', '# only', 'f-usdc')],
                         ['DDD-USD', 'EEE-USD', '', '', 'F-USDC'])
        notes = []
        ls = A.parse_lessons({'lessons': [{'kind': 'x', 'product': 'aaa', 'text': ' a '}, {'text': ''},
                                          {'product': 'bad coin', 'text': 'b'}] + [{'text': str(i)} for i in range(5)]}, notes)
        self.assertEqual([(x['kind'], x['product'], x['text']) for x in ls],
                         [('lesson', 'AAA-USD', 'a'), ('lesson', None, 'b'), ('lesson', None, '0'), ('lesson', None, '1'),
                          ('lesson', None, '2')])
        self.assertEqual(notes, ['a lesson without text left out', "a lesson's bad product left out",
                                 'more than 5 lessons, the rest left out'])
        st, why, props, notes = A.check_tune({'schema': 'nightly_tune/1', 'day': 'd', 'reason': 'r', 'proposals': [
            {'setting': 'max_risk_per_trade', 'value': 50}, {'setting': 'x', 'value': True}]}, {'day': 'd'})
        self.assertEqual((st, why, props, notes), ('applied', 'r', [{'setting': 'max_risk_per_trade', 'value': 50,
                                                                    'reason': ''}],
                                                   ['a proposal without a setting and a number left out']))
        self.assertEqual(A.check_tune({'schema': 'trade_plan/1'}, {'day': 'd'})[1], 'schema is not nightly_tune/1')

    def test_self_tune(self):
        with tempfile.TemporaryDirectory() as d:
            root, main = os.path.join(d, 'cores', 'ai'), d
            os.makedirs(os.path.join(root, 'trading'))
            os.makedirs(os.path.join(root, 'etc'))
            os.makedirs(os.path.join(main, 'var', 'oca_market'))
            json.dump({'state': 'winter'}, open(os.path.join(main, 'var', 'oca_market', 'regime.json'), 'w'))
            json.dump({'max_risk_per_trade': 400, 'min_depth_usd': 25000}, open(os.path.join(root, 'trading', 'trade_settings.json'), 'w'))
            json.dump({'max_risk_per_trade': 100}, open(os.path.join(root, 'trading', 'trade_settings_winter.json'), 'w'))
            props = [{'setting': 'max_risk_per_trade', 'value': 50, 'reason': 'r'},
                     {'setting': 'max_open_positions', 'value': 2.5, 'reason': ''},
                     {'setting': 'max_position_dollars', 'value': 9000, 'reason': ''},
                     {'setting': 'maker_fee_pct', 'value': 0.1, 'reason': ''}]
            fold = os.path.join(root, 'agent', '2026-11-25')
            self.assertEqual(A.self_tune(root, main, props, '2026-11-25T23:58:00', fold),
                             {'off': 'self-tuning is off (etc/agent_self_tune.on)'})
            open(os.path.join(root, 'etc', 'agent_self_tune.on'), 'w').close()
            res = A.self_tune(root, main, props, '2026-11-25T23:58:00', fold)
            self.assertEqual([(x['setting'], x['file'], x['old'], x['new']) for x in res['applied']],
                             [('max_risk_per_trade', 'trade_settings_winter.json', 100, 50.0),
                              ('max_open_positions', 'trade_settings.json', None, 3)])
            self.assertEqual([x['why'] for x in res['ignored']], ['outside 500-6000', 'not a self-tune setting'])
            self.assertEqual(json.load(open(os.path.join(root, 'trading', 'trade_settings_winter.json'))), {'max_risk_per_trade': 50.0})
            self.assertTrue(os.path.exists(os.path.join(root, 'trading', 'trade_settings_winter.json.bak_self_tune_20261125_235800')))
            self.assertEqual(A.self_tune(root, main, props, '2026-11-26T23:58:00', fold)['applied'], [])
            self.assertEqual(A.tune_settings(root, main)['max_risk_per_trade'], 50.0)


    def test_crypto_event_bus_types(self):
        # the OSA bus is another program's file (review 12/10): odd types are no match, never an error
        self.assertTrue(A.crypto_event({'symbols': ['COIN'], 'title': 'x'}))
        self.assertTrue(A.crypto_event({'title': 'Bitcoin ETF flows'}))
        self.assertTrue(A.crypto_event({'title': 'New tariffs announced'}))
        self.assertFalse(A.crypto_event({'title': 'A definitive guide'}))
        self.assertFalse(A.crypto_event({'title': None, 'symbols': 'COIN'}))
        self.assertFalse(A.crypto_event({'title': 5, 'symbols': [3, None]}))
        self.assertFalse(A.crypto_event({}))

if __name__ == '__main__':
    unittest.main()
