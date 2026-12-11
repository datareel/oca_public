#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
agent_policy_test.py: the 11/27 parts of cpp/bin/oca_cores agent (cpp/oca_cores/agent.h; personal 11/27: the agents
develop their own trading plans, risk strategies and caps), with a stand-in for claude on a scratch core:
  - windows with their own interval (["HH:MM", "HH:MM", every_min]) and --due's timer slack
  - etc/agent_policy.on: the policy prompt, the context (policy, account, your_settings, the policy caps as limits),
    a plan's policy merged into agent/policy.json with a dated history, bad caps left out with notes
  - a plan entry's own dollars kept, a bad one left out with a note; the plan rows carry AI_Plan and AI_Dollars
  - a plan's settings through the self-tune at once; etc/agent_self_tune_any.on: any setting of the file, its type,
    never live_ or the simulated account
  - every closed trade written once into the shared lessons as an outcome; feedback.json with today's trades
  - nightly_tune may rewrite the policy

  agent_policy_test.py --dir SCRATCH [--bin cpp/bin/oca_cores]

Writes only under SCRATCH. Exit 0 = all passed.
"""

import argparse
import json
import os
import shutil
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
ap = argparse.ArgumentParser()
ap.add_argument('--dir', required=True)
ap.add_argument('--bin', default=os.path.join(HERE, '../../cpp/bin/oca_cores'))
ap.add_argument('--trader', default=os.path.join(HERE, '../../cpp/bin/oca_trader'))
ap.add_argument('--replay', default=None, help='a recorded market (products.jsonl, bars/) with VVV-USD: the hold trader part')
a = ap.parse_args()
shutil.rmtree(a.dir, ignore_errors=True)
os.makedirs(a.dir)
FAKE = os.path.join(a.dir, 'fake_claude.py')
open(FAKE, 'w').write('''#!/usr/bin/env python3
import os, re, sys
open(os.environ['FAKE_PROMPT'], 'w').write(sys.argv[2])
m = re.search(r"Write your decision as JSON to (\\S+) and nothing else", sys.argv[2])
open(m.group(1), 'w').write(os.environ['FAKE_DECISION'])
print('{"total_cost_usd": 0.1}')
''')
os.chmod(FAKE, 0o755)
bad = 0


def check(ok, what):
    global bad
    print('%s: %s' % ('ok' if ok else 'FAIL', what))
    bad += 0 if ok else 1


main = os.path.join(a.dir, 'main')
root = os.path.join(main, 'cores', 'ai')
PROMPT = os.path.join(a.dir, 'prompt.txt')


def W(rel, text):
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, 'w').write(text)


os.makedirs(os.path.join(main, 'var', 'oca_market'))
os.makedirs(root)
json.dump({'version': 1, 'production': 'public', 'cores': {'public': {}, 'ai': {}}}, open(os.path.join(main, 'cores', 'registry.json'), 'w'))
W('core.json', json.dumps({'name': 'ai', 'run_mode': 'virtual', 'agent': {
    'enabled': True, 'own_trades': True, 'timeout_sec': 60, 'every_min': 20,
    'windows': [['09:00', '10:30', 5], ['10:30', '12:00', 20]]}}))
W('screeners/cip/reports/cip_daytrade_top10.csv', 'Product,Day_Trade_Score,Buy_Start,Stop_Exit,Sell_Target_1\nAAA-USD,60,1,0.9,1.3\n')
W('screeners/cip/trader/cip_trader_trades.csv',
  'Day,Product,Entry,Exit_Mode,Result,Net,Net_Pct,Fees,Cost,Avg_Buy,Avg_Sell,Exits\n'
  '2026-11-26,BBB-USD,full,target1,Loss,-20.25,-0.02,2,1000,2,1.96,stop\n'
  '2026-11-27,AAA-USD,full,target1,Win,12.5,0.01,2,1000,1,1.02,target1\n'
  '2026-11-27,CCC-USD,full,target1,Open,0,0,1,1000,1,,\n')
W('trading/trade_settings.json', json.dumps({'max_risk_per_trade': 400, 'downtrend_gate': 'off', 'entry_end': '12:00',
                                             'live_max_risk_per_trade': 10, 'virtual_max_order_pct_adv': 100}, indent=1))
W('trading/coinbase/virtual/account.json', json.dumps({'start_cash': 50000, 'cash': 49000, 'positions': {}}))
W('etc/agent_policy.on', '')
W('etc/agent_self_tune.on', '')
json.dump({'state': 'winter'}, open(os.path.join(main, 'var', 'oca_market', 'regime.json'), 'w'))
env = {k: v for k, v in os.environ.items() if k not in ('OCA_CORE', 'OCA_CORE_MAIN_DATA')}
env.update(OCA_DATA=main, OCA_AGENT_CLAUDE=FAKE, FAKE_PROMPT=PROMPT, OCA_AGENT_PROMPTS=os.path.join(HERE, '../../cpp/oca_cores/prompts'))


def run(at, point, decision, due=False):
    cmd = [a.bin, 'agent', '--core', 'ai', '--point', point, '--at', at] + (['--due'] if due else [])
    r = subprocess.run(cmd, env=dict(env, FAKE_DECISION=json.dumps(decision)), capture_output=True, text=True)
    return json.loads(r.stdout or 'null') or {'rc': r.returncode, 'err': r.stderr}


day = '2026-11-27'
plan = {'schema': 'trade_plan/1', 'day': day, 'side': 'long', 'reason': 'r',
        'entries': [{'product': 'AAA-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3, 'dollars': 2500},
                    {'product': 'AAA-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3}],
        'policy': {'trading_plan': 'buy reclaims of VWAP', 'risk_strategy': '1% of cash a trade',
                   'caps': {'max_position_dollars': 5000, 'max_open_positions': 3.4, 'max_daily_loss': -5, 'bogus': 1},
                   'reason': 'first policy'},
        'settings': [{'setting': 'downtrend_gate', 'value': 'record', 'reason': 'measure it'},
                     {'setting': 'live_max_risk_per_trade', 'value': 100}, {'setting': 'virtual_max_order_pct_adv', 'value': 1}]}
rec = run(day + 'T09:02:00', 'trade_plan', plan, due=True)
fold = os.path.join(root, 'agent', day)
ctx = json.load(open(os.path.join(fold, 'trade_plan_0902.context.json')))
prompt = open(PROMPT).read()
check(rec.get('status') == 'applied', 'the plan applied')
check('develop and run your own trading plan' in prompt and 'Protect the capital first' not in prompt, 'the policy prompt, no preset strategy')
check(ctx.get('policy_mode') is True and ctx['account']['cash'] == 49000 and ctx['your_settings'].get('downtrend_gate') == 'off' and
      'live_max_risk_per_trade' not in ctx['your_settings'] and ctx['limits'].get('max_position_dollars') is None,
      'the context: policy mode, the account, the settings without live_ keys, the policy caps as limits')
pol = json.load(open(os.path.join(root, 'agent', 'policy.json')))
check(pol['trading_plan'] == 'buy reclaims of VWAP' and pol['caps'] == {'max_position_dollars': 5000.0, 'max_open_positions': 3} and
      pol['history'][-1]['reason'] == 'first policy' and pol['history'][-1]['time'] == day + 'T09:02:00',
      'the policy merged into agent/policy.json with a dated history')
check(any('bogus' in n for n in rec['notes']) and any('max_daily_loss' in n for n in rec['notes']), 'bad caps left out with notes')
check(rec['entries'][0].get('dollars') == 2500, "an entry's own dollars kept")
st = rec.get('self_tune', {})
check(st.get('applied') == [] and len(st.get('ignored', [])) == 2 and 'a proposal without a setting and a number left out' in rec['notes'],
      'without agent_self_tune_any.on: numbers of the ranged settings only (none here)')
fb = json.load(open(os.path.join(fold, 'inputs', 'feedback.json')))
check('2026-11-27' in fb['days'], "feedback.json carries today's trades")
shared = [json.loads(l) for l in open(os.path.join(main, 'var', 'oca_agent_learning', 'lessons.jsonl'))]
outc = [l for l in shared if l.get('kind') == 'outcome']
check(sorted(l['product'] for l in outc) == ['AAA-USD', 'BBB-USD'] and all(l['core'] == 'ai' for l in outc),
      'every closed trade (not the open one) written into the shared lessons as an outcome')
again = run(day + 'T09:05:30', 'trade_plan', plan, due=True)
check(again.get('status') == 'skipped' and 'not due' in again.get('why', ''), 'not due 3.5 minutes later (5 minute window)')
rec2 = run(day + 'T09:06:10', 'trade_plan', dict(plan, policy={}, settings=[]), due=True)
check(rec2.get('status') == 'applied', 'due 4:10 later: the 60 s slack on a 5 minute window')
outc2 = [json.loads(l) for l in open(os.path.join(main, 'var', 'oca_agent_learning', 'lessons.jsonl')) if '"outcome"' in l]
check(len(outc2) == 2, 'an outcome is written once')
late = run(day + 'T10:40:00', 'trade_plan', plan, due=True)
check(late.get('status') == 'applied', 'the 10:30-12:00 window runs')
late2 = run(day + 'T10:50:00', 'trade_plan', plan, due=True)
check(late2.get('status') == 'skipped' and 'every 20 min' in late2.get('why', ''), 'its own 20 minute interval')
W('etc/agent_self_tune_any.on', '')
rec3 = run(day + 'T11:05:00', 'trade_plan', plan, due=True)
st3 = rec3.get('self_tune', {})
s = json.load(open(os.path.join(root, 'trading', 'trade_settings.json')))
check([x['setting'] for x in st3.get('applied', [])] == ['downtrend_gate'] and s['downtrend_gate'] == 'record' and
      s['live_max_risk_per_trade'] == 10 and s['virtual_max_order_pct_adv'] == 100,
      'agent_self_tune_any.on: any setting of the file at once, never live_ or the simulated fills')
tune = {'schema': 'nightly_tune/1', 'day': day, 'side': 'long', 'reason': 'r', 'proposals': [],
        'policy': {'risk_strategy': 'half size after a loss', 'caps': {'max_position_dollars': None}, 'reason': 'lost today'}}
rt = run(day + 'T23:58:00', 'nightly_tune', tune)
pol = json.load(open(os.path.join(root, 'agent', 'policy.json')))
check(rt.get('status') == 'applied' and pol['risk_strategy'] == 'half size after a loss' and 'max_position_dollars' not in pol['caps'] and
      pol['history'][-1]['point'] == 'nightly_tune', 'the nightly review rewrites the policy (a cap dropped with null)')
check(os.path.exists(os.path.join(fold, 'nightly_tune_2358.context.json')) and
      'policy' in json.load(open(os.path.join(fold, 'nightly_tune_2358.context.json'))), 'the nightly context carries the policy')
env['OCA_TRADER_BIN'] = a.trader
rec4 = run(day + 'T11:25:00', 'trade_plan', dict(plan, settings=[{'setting': 'downtrend_gate', 'value': 'on'}, {'setting': 'max_risk_per_trade', 'value': 90}]), due=True)
st4 = rec4.get('self_tune', {})
s = json.load(open(os.path.join(root, 'trading', 'trade_settings.json')))
check(s['downtrend_gate'] == 'record' and any(i['setting'] == 'downtrend_gate' and 'the trader refuses it' in i['why'] for i in st4.get('ignored', [])) and
      [x['setting'] for x in st4.get('applied', [])] == ['max_risk_per_trade'], 'a value the trader cannot load is refused (the trader settings check); the rest applied')
# ---- the hold models (TAM / FAM): hold_plan, the hold policy and its caps, the plan book, the hold trader
for m, rel in (('tam', 'screeners/tam/reports/tam_top10.csv'),):
    os.makedirs(os.path.join(main, 'screeners', m, 'reports'), exist_ok=True)
    open(os.path.join(main, rel), 'w').write('Product,Score,Rating\nVVV-USD,70,BUY\nBTC-USD,60,WATCH\nETH-USD,55,WATCH\n')
hp = {'schema': 'hold_plan/1', 'day': day, 'model': 'tam', 'reason': 'swing',
      'holds': [{'product': 'VVV-USD', 'dollars': 9000, 'stop': 20, 'target': 40, 'reason': 'trend'},
                {'product': 'BTC-USD', 'dollars': 1000}, {'product': 'ETH-USD', 'dollars': 1000}, {'product': 'ZZZ-USD', 'dollars': 5}],
      'policy': {'trading_plan': 'swing the leaders', 'caps': {'max_position_dollars': 4000, 'max_open_positions': 2}, 'reason': 'start'}}
rh = run(day + 'T10:10:00', 'hold_plan', hp)
rh = rh if rh.get('point') else {}
r2 = subprocess.run([a.bin, 'agent', '--core', 'ai', '--point', 'hold_plan', '--model', 'tam', '--at', day + 'T10:10:00'],
                    env=dict(env, FAKE_DECISION=json.dumps(hp)), capture_output=True, text=True)
rh = json.loads(r2.stdout or 'null') or {}
book = json.load(open(os.path.join(root, 'screeners', 'tam', 'reports', 'tam_plans.json')))
act = list(book['active'].values())
check(rh.get('status') == 'applied' and [h['product'] for h in rh['holds']] == ['VVV-USD', 'BTC-USD'] and rh['holds'][0]['dollars'] == 4000 and
      any('ZZZ-USD left out' in n for n in rh['notes']) and any('ETH-USD left out: your cap of 2' in n for n in rh['notes']),
      "hold_plan: the AI's own caps (written in the same plan) cut and limit its holds; unlisted coins left out")
check(sorted(p['product'] for p in act) == ['BTC-USD', 'VVV-USD'] and all(p['status'] == 'OPEN' and p['held'] == 1.0 for p in act) and
      [p for p in act if p['product'] == 'VVV-USD'][0]['ai_dollars'] == 4000, 'the plan book of the core: OPEN plans with the AI dollars')
pt = json.load(open(os.path.join(root, 'agent', 'policy_tam.json')))
check(pt['trading_plan'] == 'swing the leaders' and pt['caps']['max_open_positions'] == 2 and not os.path.exists(os.path.join(root, 'agent', 'policy_tam.jsonx')),
      "the hold policy in agent/policy_tam.json (apart from the CIP policy)")
ctxh = json.load(open(os.path.join(fold, 'hold_plan_tam_1010.context.json')))
check(ctxh['model'] == 'tam' and ctxh['model_top10'][0]['Product'] == 'VVV-USD' and 'policy' in ctxh, 'the hold context: the model view and the policy')
vid = [k for k, p in book['active'].items() if p['product'] == 'VVV-USD'][0]
hp2 = dict(hp, holds=[{'product': 'VVV-USD', 'dollars': 3000, 'stop': 20}], policy={})
subprocess.run([a.bin, 'agent', '--core', 'ai', '--point', 'hold_plan', '--model', 'tam', '--at', day + 'T11:10:00'],
               env=dict(env, FAKE_DECISION=json.dumps(hp2)), capture_output=True, text=True)
book = json.load(open(os.path.join(root, 'screeners', 'tam', 'reports', 'tam_plans.json')))
check(list(book['active']) == [vid] and book['active'][vid]['ai_dollars'] == 3000 and
      [c['product'] for c in book['closed']] == ['BTC-USD'] and book['closed'][0]['status'] == 'CLOSED',
      'a kept coin keeps its plan id (resized); a coin no longer named is closed')
if a.replay:
    import datetime
    from zoneinfo import ZoneInfo
    td = os.path.join(a.dir, 'trader')
    os.makedirs(os.path.join(td, 'screeners', 'tam', 'reports'))
    os.makedirs(os.path.join(td, 'trading'))
    def hold(at, plans, closed=()):
        json.dump({'active': {p['id']: p for p in plans}, 'closed': list(closed)}, open(os.path.join(td, 'screeners', 'tam', 'reports', 'tam_plans.json'), 'w'))
        t = datetime.datetime.strptime(at, '%Y-%m-%d %H:%M').replace(tzinfo=ZoneInfo('America/New_York'))
        r = subprocess.run([a.trader, 'hold', '--model', 'tam', '--data-dir', td, '--replay', a.replay, '--now', str(int(t.timestamp())),
                            '--settings-file', os.path.join(a.dir, 'none.json')], capture_output=True, text=True, env={**os.environ, 'OCA_CORE': ''})
        return r.stdout.strip() + r.stderr.strip(), json.load(open(os.path.join(td, 'trading', 'coinbase', 'virtual_tam', 'hold_book.json')))
    P = lambda **k: dict({'id': 'ai-tam-VVV-USD-1', 'product': 'VVV-USD', 'status': 'OPEN', 'held': 1.0, 'plan_time': 'x'}, **k)  # noqa: E731
    out, bk = hold('2026-11-22 08:00', [P(ai_dollars=2000)])
    e = bk.get('ai-tam-VVV-USD-1', {})
    check(e.get('held', 0) > 0 and abs(e['cost'] - 2000) < 60, 'the hold trader buys the AI dollars at the price now (%s)' % out[:80])
    out, bk = hold('2026-11-22 10:00', [P(ai_dollars=2000, stop=1000.0)])
    e = bk['ai-tam-VVV-USD-1']
    check(e.get('held', 1) == 0 and 'stop' in (e.get('exit_reason') or ''), "at or under the AI's stop: sold (%s)" % out[:80])
    out, bk = hold('2026-11-22 14:00', [P(ai_dollars=2000, stop=1000.0)])
    check(bk['ai-tam-VVV-USD-1'].get('held', 1) == 0, 'not bought again on the same plan after its stop')
    hold('2026-11-22 18:00', [P(ai_dollars=2000, stop=1000.0)])
    n = record = None
    # the closed hold is written as an outcome by the next hold_plan of a core (record_hold_outcomes): checked with the core below
    shutil.copytree(os.path.join(td, 'trading', 'coinbase', 'virtual_tam'), os.path.join(root, 'trading', 'coinbase', 'virtual_tam'), dirs_exist_ok=True)
    subprocess.run([a.bin, 'agent', '--core', 'ai', '--point', 'hold_plan', '--model', 'tam', '--at', day + 'T12:10:00'],
                   env=dict(env, FAKE_DECISION=json.dumps(hp2)), capture_output=True, text=True)
    outs = [json.loads(l) for l in open(os.path.join(main, 'var', 'oca_agent_learning', 'lessons.jsonl')) if '"outcome"' in l and '"tam"' in l]
    check(len(outs) == 1 and outs[0]['model'] == 'tam' and outs[0]['product'] == 'VVV-USD', 'a closed hold written once into the shared lessons as an outcome')
print('agent policy test: %d failed' % bad)
raise SystemExit(1 if bad else 0)
