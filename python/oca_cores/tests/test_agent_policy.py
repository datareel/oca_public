# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The 11/27 parts of oca_cores.agent (owner 11/27: the agents develop their own trading plans, risk strategies and
caps; oca_prod d4c1a69 / effd035 / c402dfa, whose automate/tests/agent_policy_test.py runs the same checks on both
programs): windows with their own interval and the due slack, the policy prompt and context, a plan's policy merged into
agent/policy.json, entry dollars and the plan rows' AI_Plan / AI_Dollars, a plan's settings through the self-tune
(agent_self_tune_any.on: any setting, never live_ or the simulated fills; a value the trader cannot load refused),
closed trades written once as shared outcomes, the nightly review rewriting the policy, and the TAM / FAM hold_plan
(the hold policy and its caps, the core's plan book, plan ids kept or closed)."""

import datetime
import json
import os
import tempfile
import unittest

from oca_cores import agent as A

DAY = '2026-11-27'


class AgentPolicyTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.main = os.path.join(self.tmp.name, 'main')
        self.root = os.path.join(self.main, 'cores', 'ai')
        os.makedirs(os.path.join(self.main, 'var', 'oca_market'))
        os.makedirs(self.root)
        json.dump({'version': 1, 'production': 'public', 'cores': {'public': {}, 'ai': {}}},
                  open(os.path.join(self.main, 'cores', 'registry.json'), 'w'))
        self.w('core.json', json.dumps({'name': 'ai', 'run_mode': 'virtual', 'agent': {
            'enabled': True, 'own_trades': True, 'timeout_sec': 60, 'every_min': 20,
            'windows': [['09:00', '10:30', 5], ['10:30', '12:00', 20]]}}))
        self.w('screeners/cip/reports/cip_daytrade_top10.csv',
               'Product,Day_Trade_Score,Buy_Start,Stop_Exit,Sell_Target_1\nAAA-USD,60,1,0.9,1.3\n')
        self.w('screeners/cip/trader/cip_trader_trades.csv',
               'Day,Product,Entry,Exit_Mode,Result,Net,Net_Pct,Fees,Cost,Avg_Buy,Avg_Sell,Exits\n'
               '2026-11-26,BBB-USD,full,target1,Loss,-20.25,-0.02,2,1000,2,1.96,stop\n'
               '2026-11-27,AAA-USD,full,target1,Win,12.5,0.01,2,1000,1,1.02,target1\n'
               '2026-11-27,CCC-USD,full,target1,Open,0,0,1,1000,1,,\n')
        self.w('trading/trade_settings.json', json.dumps({'max_risk_per_trade': 400, 'downtrend_gate': 'off',
                                                          'entry_end': '12:00', 'live_max_risk_per_trade': 10,
                                                          'virtual_max_order_pct_adv': 100}, indent=1))
        self.w('trading/coinbase/virtual/account.json', json.dumps({'start_cash': 50000, 'cash': 49000, 'positions': {}}))
        self.w('etc/agent_policy.on', '')
        self.w('etc/agent_self_tune.on', '')
        json.dump({'state': 'winter'}, open(os.path.join(self.main, 'var', 'oca_market', 'regime.json'), 'w'))
        self.env = {'OCA_DATA': self.main}
        self.prompts = []

    def tearDown(self):
        self.tmp.cleanup()

    def w(self, rel, text):
        p = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, 'w').write(text)

    def run_at(self, at, point, decision, due=False, model=''):
        def runner(cfg, prompt, cpath, dpath):
            self.prompts.append(prompt)
            open(dpath, 'w').write(json.dumps(decision))
            return {'backend': 'claude_code', 'ok': True, 'cost_usd': 0.1}
        return A.run('ai', datetime.datetime.fromisoformat(at), env=self.env, claude_runner=runner, at=at,
                     point=point, due=due, model=model)

    def plan(self, **kw):
        p = {'schema': 'trade_plan/1', 'day': DAY, 'side': 'long', 'reason': 'r',
             'entries': [{'product': 'AAA-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3, 'dollars': 2500},
                         {'product': 'AAA-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3}],
             'policy': {'trading_plan': 'buy reclaims of VWAP', 'risk_strategy': '1% of cash a trade',
                        'caps': {'max_position_dollars': 5000, 'max_open_positions': 3.4, 'max_daily_loss': -5,
                                 'bogus': 1}, 'reason': 'first policy'},
             'settings': [{'setting': 'downtrend_gate', 'value': 'record', 'reason': 'measure it'},
                          {'setting': 'live_max_risk_per_trade', 'value': 100},
                          {'setting': 'virtual_max_order_pct_adv', 'value': 1}]}
        p.update(kw)
        return p

    def test_trade_plan_policy(self):
        rec = self.run_at(DAY + 'T09:02:00', 'trade_plan', self.plan(), due=True)
        self.assertEqual(rec['status'], 'applied')
        self.assertIn('develop and run your own trading plan', self.prompts[-1])
        ctx = json.load(open(os.path.join(self.root, 'agent', DAY, 'trade_plan_0902.context.json')))
        self.assertTrue(ctx['policy_mode'])
        self.assertEqual(ctx['account']['cash'], 49000)
        self.assertNotIn('live_max_risk_per_trade', ctx['your_settings'])
        self.assertIsNone(ctx['limits']['max_position_dollars'])
        pol = json.load(open(os.path.join(self.root, 'agent', 'policy.json')))
        self.assertEqual(pol['caps'], {'max_position_dollars': 5000.0, 'max_open_positions': 3})
        self.assertEqual(pol['history'][-1]['time'], DAY + 'T09:02:00')
        self.assertTrue(any('bogus' in n for n in rec['notes']) and any('max_daily_loss' in n for n in rec['notes']))
        self.assertEqual(rec['entries'][0]['dollars'], 2500)
        self.assertEqual((rec['self_tune']['applied'], len(rec['self_tune']['ignored'])), ([], 2))
        fb = json.load(open(os.path.join(self.root, 'agent', DAY, 'inputs', 'feedback.json')))
        self.assertIn(DAY, fb['days'])
        lessons = os.path.join(self.main, 'var', 'oca_agent_learning', 'lessons.jsonl')
        outc = [json.loads(x) for x in open(lessons) if '"outcome"' in x]
        self.assertEqual(sorted(x['product'] for x in outc), ['AAA-USD', 'BBB-USD'])
        rows = A.plan_rows(self.root, DAY, A.agent_config({'agent': {'enabled': True, 'own_trades': True}}), [])
        self.assertEqual((rows[0]['AI_Plan'], rows[0]['AI_Dollars']), (DAY + 'T09:02:00', 2500.0))
        # the window's own 5 minute interval with 60 s of slack; the later window's own 20
        self.assertIn('not due', self.run_at(DAY + 'T09:05:30', 'trade_plan', self.plan(), due=True)['why'])
        self.assertEqual(self.run_at(DAY + 'T09:06:10', 'trade_plan', self.plan(policy={}, settings=[]), due=True)['status'],
                         'applied')
        self.assertEqual(len([x for x in open(lessons) if '"outcome"' in x]), 2)       # written once
        self.assertEqual(self.run_at(DAY + 'T10:40:00', 'trade_plan', self.plan(), due=True)['status'], 'applied')
        self.assertIn('every 20 min', self.run_at(DAY + 'T10:50:00', 'trade_plan', self.plan(), due=True)['why'])
        # any setting with agent_self_tune_any.on, never live_ or the simulated fills
        self.w('etc/agent_self_tune_any.on', '')
        rec = self.run_at(DAY + 'T11:05:00', 'trade_plan', self.plan(), due=True)
        s = json.load(open(os.path.join(self.root, 'trading', 'trade_settings.json')))
        self.assertEqual([x['setting'] for x in rec['self_tune']['applied']], ['downtrend_gate'])
        self.assertEqual((s['downtrend_gate'], s['live_max_risk_per_trade'], s['virtual_max_order_pct_adv']),
                         ('record', 10, 100))
        rec = self.run_at(DAY + 'T11:25:00', 'trade_plan', self.plan(settings=[
            {'setting': 'downtrend_gate', 'value': 'on'}, {'setting': 'max_risk_per_trade', 'value': 90}]), due=True)
        self.assertTrue(any(i['setting'] == 'downtrend_gate' and 'the trader refuses it' in i['why']
                            for i in rec['self_tune']['ignored']))
        self.assertEqual([x['setting'] for x in rec['self_tune']['applied']], ['max_risk_per_trade'])
        # the nightly review rewrites the policy (a cap dropped with null)
        rt = self.run_at(DAY + 'T23:58:00', 'nightly_tune', {
            'schema': 'nightly_tune/1', 'day': DAY, 'reason': 'r', 'proposals': [],
            'policy': {'risk_strategy': 'half size after a loss', 'caps': {'max_position_dollars': None},
                       'reason': 'lost today'}})
        pol = json.load(open(os.path.join(self.root, 'agent', 'policy.json')))
        self.assertEqual((rt['status'], pol['risk_strategy'], pol['history'][-1]['point']),
                         ('applied', 'half size after a loss', 'nightly_tune'))
        self.assertNotIn('max_position_dollars', pol['caps'])

    def test_hold_plan(self):
        os.makedirs(os.path.join(self.main, 'screeners', 'tam', 'reports'))
        open(os.path.join(self.main, 'screeners', 'tam', 'reports', 'tam_top10.csv'), 'w').write(
            'Product,Score,Rating\nVVV-USD,70,BUY\nBTC-USD,60,WATCH\nETH-USD,55,WATCH\n')
        hp = {'schema': 'hold_plan/1', 'day': DAY, 'model': 'tam', 'reason': 'swing',
              'holds': [{'product': 'VVV-USD', 'dollars': 9000, 'stop': 20, 'target': 40, 'reason': 'trend'},
                        {'product': 'BTC-USD', 'dollars': 1000}, {'product': 'ETH-USD', 'dollars': 1000},
                        {'product': 'ZZZ-USD', 'dollars': 5}],
              'policy': {'trading_plan': 'swing the leaders',
                         'caps': {'max_position_dollars': 4000, 'max_open_positions': 2}, 'reason': 'start'}}
        self.assertEqual(self.run_at(DAY + 'T10:10:00', 'hold_plan', hp)['why'], 'hold_plan needs --model tam or fam')
        rh = self.run_at(DAY + 'T10:10:00', 'hold_plan', hp, model='tam')
        self.assertEqual(rh['status'], 'applied')
        self.assertEqual([h['product'] for h in rh['holds']], ['VVV-USD', 'BTC-USD'])
        self.assertEqual(rh['holds'][0]['dollars'], 4000)
        self.assertTrue(any('ZZZ-USD left out' in n for n in rh['notes']))
        self.assertTrue(any('ETH-USD left out: your cap of 2' in n for n in rh['notes']))
        path = os.path.join(self.root, 'screeners', 'tam', 'reports', 'tam_plans.json')
        book = json.load(open(path))
        self.assertEqual(sorted(p['product'] for p in book['active'].values()), ['BTC-USD', 'VVV-USD'])
        vid = [k for k, p in book['active'].items() if p['product'] == 'VVV-USD'][0]
        self.assertEqual(book['active'][vid]['ai_dollars'], 4000)
        self.assertEqual(json.load(open(os.path.join(self.root, 'agent', 'policy_tam.json')))['trading_plan'],
                         'swing the leaders')
        self.run_at(DAY + 'T11:10:00', 'hold_plan',
                    dict(hp, holds=[{'product': 'VVV-USD', 'dollars': 3000, 'stop': 20}], policy={}), model='tam')
        book = json.load(open(path))
        self.assertEqual((list(book['active']), book['active'][vid]['ai_dollars']), ([vid], 3000))
        self.assertEqual([c['product'] for c in book['closed']], ['BTC-USD'])


if __name__ == '__main__':
    unittest.main()
