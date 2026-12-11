#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
agent_feedback_test.py: the 11/25 parts of cpp/bin/oca_cores agent (cpp/oca_cores/agent.h; OSA 1ea5fa2 / da88a38),
with a stand-in for claude (OCA_AGENT_CLAUDE) on a scratch core:
  - the core's today list (etc/today_list.json: a .txt and a .json file) in the context, its coins allowed in a plan
  - the inputs: feedback.json (the report card after AI cost), agent_lessons.jsonl, news_by_product.json
  - lessons: a plan's lessons checked (5 at most, kind, product) and shared in var/oca_agent_learning/lessons.jsonl
  - nightly_tune: runs outside the windows, once a day with --due; proposals recorded; self-tuning only with
    etc/agent_self_tune.on, only listed settings inside their ranges, written to the file that sets them (the regime
    overlay in use or trade_settings.json), each file backed up, the changes in agent/<day>/self_tune.jsonl

  agent_feedback_test.py --dir SCRATCH [--public <oca_public python/ folder>]

--public runs the same checks on oca_public's twin (python3 -m oca_cores.agent run) instead of cpp/bin/oca_cores.

Writes only under SCRATCH. Exit 0 = all passed.
"""

import argparse
import glob
import json
import os
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ap = argparse.ArgumentParser()
ap.add_argument('--dir', required=True)
ap.add_argument('--bin', default=os.path.join(HERE, '../../cpp/bin/oca_cores'))
ap.add_argument('--public', default=None, help="oca_public's python/ folder: test its oca_cores.agent")
a = ap.parse_args()
shutil.rmtree(a.dir, ignore_errors=True)
os.makedirs(a.dir)
FAKE = os.path.join(a.dir, 'fake_claude.py')
open(FAKE, 'w').write('''#!/usr/bin/env python3
import os, re, sys
m = re.search(r"Write your decision as JSON to (\\S+) and nothing else", sys.argv[2])
open(m.group(1), 'w').write(os.environ['FAKE_DECISION'])
print('{"total_cost_usd": 0.25}')
''')
os.chmod(FAKE, 0o755)
bad = 0


def check(ok, what):
    global bad
    print('%s: %s' % ('ok' if ok else 'FAIL', what))
    bad += 0 if ok else 1


main = os.path.join(a.dir, 'main')
root = os.path.join(main, 'cores', 'ai')
W = lambda rel, text: (os.makedirs(os.path.dirname(os.path.join(root, rel)), exist_ok=True), open(os.path.join(root, rel), 'w').write(text))
os.makedirs(os.path.join(main, 'var', 'oca_market'))
os.makedirs(root)
os.makedirs(os.path.join(main, 'var', 'oca_news'))
json.dump({'version': 1, 'production': 'public', 'cores': {'public': {}, 'ai': {}}}, open(os.path.join(main, 'cores', 'registry.json'), 'w'))
W('core.json', json.dumps({'name': 'ai', 'agent': {'enabled': True, 'own_trades': True, 'windows': [['09:00', '12:00']], 'timeout_sec': 60}}))
W('screeners/cip/reports/cip_daytrade_top10.csv', 'Product,Day_Trade_Score,Buy_Start,Stop_Exit,Sell_Target_1\nAAA-USD,60,1,0.9,1.3\n')
W('screeners/cip/trader/cip_trader_trades.csv',
  'Day,Product,Entry,Exit_Mode,Result,Net,Net_Pct,Fees,Cost,Avg_Buy,Avg_Sell,Exits\n'
  '2026-11-23,AAA-USD,full,target1,Win,12.5,0.01,2,1000,1,1.02,target1\n'
  '2026-11-24,BBB-USD,full,target1,Loss,-20.25,-0.02,2,1000,2,1.96,stop\n'
  '2026-11-25,CCC-USD,full,target1,Win,99,0.1,2,1000,1,1.1,target1\n')
W('agent/2026-11-24/costs.jsonl', '{"cost_usd": 0.5}\n')
W('trading/trade_settings.json', json.dumps({'max_risk_per_trade': 400, 'max_open_positions': 8, 'min_depth_usd': 25000}, indent=1))
W('trading/trade_settings_winter.json', json.dumps({'max_risk_per_trade': 100, 'max_open_positions': 2}, indent=1))
json.dump({'state': 'winter'}, open(os.path.join(main, 'var', 'oca_market', 'regime.json'), 'w'))
open(os.path.join(main, 'var', 'oca_news', '2026-11-24.jsonl'), 'w').write(
    json.dumps({'time': '2026-11-24T10:00:00Z', 'title': 'old DDD news', 'products': ['DDD-USD'], 'tone': 'bullish', 'url': 'x'}) + '\n')
open(os.path.join(main, 'var', 'oca_news', '2026-11-25.jsonl'), 'w').write(
    json.dumps({'time': '2026-11-25T10:00:00Z', 'title': 'DDD listing', 'products': ['DDD-USD'], 'tone': 'bullish'}) + '\nbad\n' +
    json.dumps({'time': '2026-11-25T11:00:00Z', 'title': 'ZZZ hack', 'products': ['ZZZ-USD'], 'tone': 'bearish'}) + '\n')
W('etc/today.txt', '# owner picks\nddd\nEEE-USD  # a comment\nnot a coin!\nDDD-USD\n')
W('etc/today_list.json', json.dumps({'source': 'file:etc/today.txt'}))
env = {k: v for k, v in os.environ.items() if k not in ('OCA_CORE', 'OCA_CORE_MAIN_DATA')}
env.update(OCA_DATA=main, OCA_AGENT_CLAUDE=FAKE)


def run(at, point, decision, due=False):
    if a.public:
        cmd = [sys.executable, '-m', 'oca_cores.agent', 'run', '--core', 'ai', '--point', point, '--at', at]
        e = dict(env, FAKE_DECISION=json.dumps(decision), PYTHONPATH=a.public)
    else:
        cmd = [a.bin, 'agent', '--core', 'ai', '--point', point, '--at', at]
        e = dict(env, FAKE_DECISION=json.dumps(decision))
    r = subprocess.run(cmd + (['--due'] if due else []), env=e, cwd=a.public or None, capture_output=True, text=True)
    return json.loads(r.stdout or 'null') or {'rc': r.returncode, 'err': r.stderr}


plan = {'schema': 'trade_plan/1', 'day': '2026-11-25', 'side': 'long', 'reason': 'r',
        'entries': [{'product': 'DDD-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3},
                    {'product': 'ZZZ-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3}],
        'lessons': [{'kind': 'lesson', 'product': 'ddd', 'text': ' waited for the reclaim '},
                    {'kind': 'oops', 'text': 'kind falls back to lesson'}, {'text': '  '},
                    {'kind': 'news', 'product': 'not a coin!', 'text': 'bad product'},
                    {'text': 'four'}, {'text': 'five'}, {'text': 'six, left out'}]}
rec = run('2026-11-25T10:00:00', 'trade_plan', plan)
fold = os.path.join(root, 'agent', '2026-11-25')
ctx = json.load(open(os.path.join(fold, 'trade_plan_1000.context.json')))
check(ctx.get('today_list') == ['DDD-USD', 'EEE-USD'] and open(os.path.join(root, 'etc', 'today_list.txt')).read().endswith('DDD-USD\nEEE-USD\n'),
      'the today list (txt: bare symbols get -USD, comments and bad lines out, no duplicates) in the context and today_list.txt')
check(rec.get('status') == 'applied' and [e['product'] for e in rec['entries']] == ['DDD-USD'] and
      'ZZZ-USD left out: not on the picks, the candidates or the today list' in rec['notes'], 'a today-list coin may be planned; others not')
check([l['text'] for l in rec.get('lessons', [])] == ['waited for the reclaim', 'kind falls back to lesson', 'bad product', 'four', 'five'] and
      rec['lessons'][0]['product'] == 'DDD-USD' and rec['lessons'][1]['kind'] == 'lesson' and rec['lessons'][2]['product'] is None and
      'a lesson without text left out' in rec['notes'] and "a lesson's bad product left out" in rec['notes'] and
      'more than 5 lessons, the rest left out' in rec['notes'], 'lessons: 5 at most, kind and product checked, notes for the rest')
shared = [json.loads(l) for l in open(os.path.join(main, 'var', 'oca_agent_learning', 'lessons.jsonl'))]
check(len(shared) == 5 and shared[0]['core'] == 'ai' and shared[0]['point'] == 'trade_plan' and shared[0]['time'] == '2026-11-25T10:00:00',
      'the lessons shared in var/oca_agent_learning/lessons.jsonl')
ind = os.path.join(fold, 'inputs')
fb = json.load(open(os.path.join(ind, 'feedback.json')))
check(fb['days'] == ['2026-11-23', '2026-11-24'] and fb['totals'] == {'trades': 2, 'wins': 1, 'losses': 1, 'net': -7.75, 'fees': 4.0} and
      fb['ai_cost_total'] == 0.5 and fb['net_after_ai_cost'] == -8.25 and len(fb['trades']) == 2,
      'feedback.json: the days before today, totals, the AI cost before this run and the net after it')
nb = json.load(open(os.path.join(ind, 'news_by_product.json')))
check(list(nb) == ['DDD-USD'] and [i['title'] for i in nb['DDD-USD']] == ['DDD listing', 'old DDD news'] and 'url' not in nb['DDD-USD'][1],
      'news_by_product.json: the context coins only, newest first, today and yesterday')
al = open(os.path.join(ind, 'agent_lessons.jsonl')).read()
check(al == '', 'agent_lessons.jsonl: the lessons before this run (none yet)')

W('etc/today.json', json.dumps({'products': ['fff-usd', 'GGG']}))
W('etc/today_list.json', json.dumps({'source': 'file:etc/today.json', 'max': 1}))
plan2 = dict(plan, entries=[{'product': 'FFF-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3}], lessons=[])
rec = run('2026-11-25T10:20:00', 'trade_plan', plan2)
check(json.load(open(os.path.join(fold, 'trade_plan_1020.context.json')))['today_list'] == ['FFF-USD'] and rec['entries'][0]['product'] == 'FFF-USD'
      and 'lessons' not in rec, 'a .json today list with max; no lessons, no lessons key')
check(open(os.path.join(ind, 'agent_lessons.jsonl')).read().count('\n') == 5, 'the next run reads the shared lessons')

tune = {'schema': 'nightly_tune/1', 'day': '2026-11-25', 'side': 'long', 'reason': 'two losses',
        'proposals': [{'setting': 'max_risk_per_trade', 'value': 50, 'reason': 'smaller'},
                      {'setting': 'max_open_positions', 'value': 1.4, 'reason': 'fewer'},
                      {'setting': 'min_depth_usd', 'value': 50000.0, 'reason': 'thin books'},
                      {'setting': 'max_position_dollars', 'value': 9000},
                      {'setting': 'maker_fee_pct', 'value': 0.1},
                      {'setting': 'max_spread_pct', 'value': 'tight'}],
        'lessons': [{'kind': 'lesson', 'text': 'stop chasing'}]}
rec = run('2026-11-25T23:58:00', 'nightly_tune', tune)
tctx = json.load(open(os.path.join(fold, 'nightly_tune_2358.context.json')))
check(rec.get('status') == 'applied' and len(rec['proposals']) == 5 and rec['self_tune'] == {'off': 'self-tuning is off (etc/agent_self_tune.on)'} and
      'a proposal without a setting and a number left out' in rec['notes'] and rec['lessons'][0]['text'] == 'stop chasing',
      'nightly_tune outside the windows: proposals recorded, self-tuning off without the flag')
check(tctx['settings']['max_risk_per_trade'] == 100 and tctx['settings']['min_depth_usd'] == 25000 and tctx['self_tune'] is False and
      tctx['ranges']['max_risk_per_trade'] == [25, 100] and 'picks' not in tctx, 'the tune context: the settings in use (the winter overlay first), the ranges')
check(json.load(open(os.path.join(root, 'trading', 'trade_settings_winter.json')))['max_risk_per_trade'] == 100, 'no flag: no setting changed')
rec = run('2026-11-25T23:59:00', 'nightly_tune', tune, due=True)
check(rec.get('status') == 'skipped' and rec['why'] == 'not due (once a day, done at 23:58)', '--due: once a day')

W('etc/agent_self_tune.on', '')
rec = run('2026-11-26T23:58:00', 'nightly_tune', dict(tune, day='2026-11-26'))
st = rec.get('self_tune', {})
win = json.load(open(os.path.join(root, 'trading', 'trade_settings_winter.json')))
base = json.load(open(os.path.join(root, 'trading', 'trade_settings.json')))
check([(x['setting'], x['file'], x['old'], x['new']) for x in st.get('applied', [])] ==
      [('max_risk_per_trade', 'trade_settings_winter.json', 100, 50.0), ('max_open_positions', 'trade_settings_winter.json', 2, 1),
       ('min_depth_usd', 'trade_settings.json', 25000, 50000)],
      'self-tuning: the overlay in use gets the keys it holds, the file the rest; whole numbers rounded')
check(win == {'max_risk_per_trade': 50.0, 'max_open_positions': 1} and base['min_depth_usd'] == 50000 and base['max_risk_per_trade'] == 400,
      'the files changed only in those keys')
check(sorted(x['setting'] for x in st.get('ignored', [])) == ['maker_fee_pct', 'max_position_dollars'] and
      any('outside 500-6000' == x['why'] for x in st['ignored']), 'out of range and unlisted settings ignored')
baks = sorted(os.path.basename(p) for p in glob.glob(os.path.join(root, 'trading', '*.bak_self_tune_*')))
check(baks == ['trade_settings.json.bak_self_tune_20261126_235800', 'trade_settings_winter.json.bak_self_tune_20261126_235800'] and
      json.load(open(os.path.join(root, 'trading', baks[1])))['max_risk_per_trade'] == 100, 'each changed file backed up first')
log = [json.loads(l) for l in open(os.path.join(root, 'agent', '2026-11-26', 'self_tune.jsonl'))]
check(len(log) == 1 and len(log[0]['applied']) == 3 and len(log[0]['backups']) == 2, 'the changes logged in self_tune.jsonl')
rec = run('2026-11-27T23:58:00', 'nightly_tune', dict(tune, day='2026-11-27'))
check(rec['self_tune']['applied'] == [] and all(x['why'].startswith('already') or 'outside' in x['why'] or 'not a self' in x['why']
                                                for x in rec['self_tune']['ignored']), 'the same proposals again: nothing to change')
os.makedirs(os.path.join(root, 'agent'), exist_ok=True)
open(os.path.join(root, 'agent', 'KILL'), 'w').write('stop\n')
rec = run('2026-11-28T23:58:00', 'nightly_tune', dict(tune, day='2026-11-28'))
check(rec.get('status') == 'skipped' and rec['why'] == 'killed: stop', 'the kill switch stops the nightly review too')
print('agent feedback test: %d failed' % bad)
sys.exit(1 if bad else 0)
