#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
agent_parity.py: cpp/bin/oca_cores agent (cpp/oca_cores/agent.h) against oca_public's oca_cores.agent run on the same
roots, with a stand-in for claude (OCA_AGENT_CLAUDE) that writes a given decision: the context file, decisions.jsonl
and runs.log must be the same JSON; cases: a good review, time windows (outside, inside, past midnight), a wrong schema, a product not on the list, a bad keep, no
decision, a failed run, the agent off, no picks; the trade_plan point (11/25, OSA's ai_trader): a good plan with
bad entries left out, a wrong side, the kill switch, the cost cap, not due, the command backend (file and stdout
replies), the Claude Code cost into costs.jsonl and the judgment inputs copied into inputs/; the 11/25 feedback
(OSA 1ea5fa2 / da88a38): the report card, the shared lessons and the news per product in inputs/, a plan's lessons
shared in var/oca_agent_learning/lessons.jsonl, the today list, and nightly_tune (outside the windows, --due once a
day, self-tuning off and on: the settings files, their backups and self_tune.jsonl); the 12/21 research inputs
(books_scoreboard.json, entry_levels_review.json, experiments.jsonl, my_learning.jsonl) and a plan's experiments.

  agent_parity.py --public <oca_public python/ folder> --dir OUT

Writes only under OUT. Exit 0 = equal.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_cores'))
a = ap.parse_args()
AT = '2026-11-24T21:45:00'
FAKE = os.path.join(a.dir, 'fake_claude.py')
os.makedirs(a.dir, exist_ok=True)
with open(FAKE, 'w') as f:
    f.write('''#!/usr/bin/env python3
import os, re, sys
m = re.search(r"Write your decision as JSON to (\\S+) and nothing else", sys.argv[2])
body = os.environ.get('FAKE_DECISION')
if body is not None and body != 'NONE':
    open(m.group(1), 'w').write(body)
print(os.environ.get('FAKE_STDOUT', '{"fake": true}'))
sys.exit(int(os.environ.get('FAKE_RC', '0')))
''')
os.chmod(FAKE, 0o755)
FAKE_CMD = os.path.join(a.dir, 'fake_cmd.py')
with open(FAKE_CMD, 'w') as f:
    f.write('''#!/usr/bin/env python3
import os, sys
body = os.environ.get('FAKE_DECISION')
if os.environ.get('FAKE_REPLY') == 'stdout':
    print('```json\\n' + body + '\\n```')
else:
    open(sys.argv[2], 'w').write(body)
    print('done ' + os.path.basename(sys.argv[3]) + ' ' + str(len(sys.argv[1]) > 100))
''')
os.chmod(FAKE_CMD, 0o755)


def make(main, enabled=True, picks=True, windows=None, extra=None, pre=None):
    shutil.rmtree(main, ignore_errors=True)
    os.makedirs(os.path.join(main, 'cores', 'ai', 'screeners', 'cip', 'reports'))
    os.makedirs(os.path.join(main, 'cores', 'ai', 'screeners', 'cip', 'trader'))
    os.makedirs(os.path.join(main, 'var', 'oca_market'))
    os.makedirs(os.path.join(main, 'var', 'oca_news'))
    json.dump({'version': 1, 'production': 'public', 'cores': {'public': {}, 'ai': {}}},
              open(os.path.join(main, 'cores', 'registry.json'), 'w'))
    ag = {'enabled': enabled, 'timeout_sec': 60}
    if windows is not None:
        ag['windows'] = windows
    ag.update(extra or {})
    json.dump({'name': 'ai', 'agent': ag}, open(os.path.join(main, 'cores', 'ai', 'core.json'), 'w'))
    rows = 'Product,Day_Trade_Score,Collapse_Risk,Entry_Style,Buy_Start,Stop_Exit,Sell_Target_1,Reward_Risk,Warnings,Entry_Window,Peak_State,Change_24h,RVOL,Spread_Pct,Other\n'
    if picks:
        rows += 'AAA-USD,62.0,Low,Full size,0.642225,0.605346,0.678095,2.75,,"now until Tue 13:00 ET (4h left)",in,0.0123,8.6,0.09,x\n'
        rows += 'BBB-USD,33,High,Scale in,2.5,2.3,2.9,1.1,"thin, wide",later,ahead,-0.24,nan,,y\n'
    open(os.path.join(main, 'cores', 'ai', 'screeners', 'cip', 'reports', 'cip_daytrade_top10.csv'), 'w').write(rows)
    open(os.path.join(main, 'cores', 'ai', 'screeners', 'cip', 'trader', 'cip_trader_days.csv'), 'w').write(
        'Day,Trades,Wins,Win_Rate,Net,Fees,Cumulative,Note\n2026-11-24,2,1,0.5,-3.25,4.1,-10.5,\n')
    json.dump({'state': 'winter', 'drawdown_pct': 38.8, 'cycle_drawdown_pct': 52.4, 'fear_greed': 11, 'btc_change_24h': -0.01,
               'btc_change_7d': -0.06, 'days_to_halving': 508, 'narrative': 'BTC is ... a crypto winter'},
              open(os.path.join(main, 'var', 'oca_market', 'regime.json'), 'w'))
    json.dump({'items': [{'id': '1', 'time': '2026-11-24T20:00:00Z', 'title': 'Héllo hack', 'tone': 'bearish',
                          'products': ['BBB-USD'], 'market_wide': False, 'weight': 3}]},
              open(os.path.join(main, 'var', 'oca_news', 'breaking.json'), 'w'))
    open(os.path.join(main, 'cores', 'ai', 'screeners', 'cip', 'reports', 'cip_candidates.csv'), 'w').write(
        'Product,CIP_Score,Direction,Close,Change_1h,Change_24h,RVOL,ATR_Pct,RSI_14,Daily_Trend,Entry,Stop,Target_1,X\n' +
        ''.join('C%02d-USD,%d,Bullish,1.%d,0.01,-0.02,1.5,3.2,48,Bearish,1.0,0.9,1.3,q\n' % (i, 90 - i, i) for i in range(25)))
    open(os.path.join(main, 'cores', 'ai', 'screeners', 'cip', 'reports', 'cip_peak_hours.csv'), 'w').write('Hour,Volume\n9,1.5\n')
    os.makedirs(os.path.join(main, 'cores', 'ai', 'trading'), exist_ok=True)
    json.dump({'max_risk_per_trade': 25, 'max_position_dollars': 1000, 'max_open_positions': 3},
              open(os.path.join(main, 'cores', 'ai', 'trading', 'trade_settings.json'), 'w'))
    os.makedirs(os.path.join(main, 'cores', 'ai', 'screeners', 'cip', 'validation'), exist_ok=True)
    open(os.path.join(main, 'cores', 'ai', 'screeners', 'cip', 'validation', 'learning.jsonl'), 'w').write(
        ''.join('{"n": %d}\n' % i for i in range(205)))
    os.makedirs(os.path.join(main, 'cores', 'ai', 'trading', 'coinbase', 'virtual'), exist_ok=True)
    open(os.path.join(main, 'cores', 'ai', 'trading', 'coinbase', 'virtual', '2026-11-24.jsonl'), 'w').write(
        '{"event": "entry_skip"}\n{"event": "similar_setups", "n": 3}\n')
    os.makedirs(os.path.join(main, 'var', 'oca_market', 'trades', '2026-11-24'))
    for n in ('BBB-USD.jsonl', 'AAA-USD.jsonl'):
        open(os.path.join(main, 'var', 'oca_market', 'trades', '2026-11-24', n), 'w').write('{"a": 1}\n{"last": "%s"}\n' % n)
    os.makedirs(os.path.join(main, 'var', 'oca_cone'))
    open(os.path.join(main, 'var', 'oca_cone', 'forecast_model.json'), 'w').write('{"cone": 1}\n')
    for rel, text in (pre or {}).items():
        q = os.path.join(main, 'cores', 'ai', rel)
        os.makedirs(os.path.dirname(q), exist_ok=True)
        open(q, 'w').write(text)


good = json.dumps({'schema': 'pick_review/1', 'day': '2026-11-24', 'keep': ['AAA-USD'],
                   'drop': [{'product': 'BBB-USD', 'reason': 'bad headline'}], 'reason': 'winter', 'context': 'x'})
plan = json.dumps({'schema': 'trade_plan/1', 'day': '2026-11-24', 'side': 'long', 'reason': 'support holds',
                   'entries': [{'product': 'aaa-usd', 'buy': 0.64, 'stop': 0.61, 'target': 0.72, 'reason': 'reclaim'},
                               {'product': 'BBB-USD', 'buy': 2.5, 'stop': 2.6, 'target': 2.9},
                               {'product': 'C03-USD', 'buy': 1.03, 'stop': 0.97, 'target': 1.2, 'reason': 'base'},
                               {'product': 'AAA-USD', 'buy': 0.65, 'stop': 0.6, 'target': 0.8},
                               {'product': 'ZZZ-USD', 'buy': 1, 'stop': 0.5, 'target': 2},
                               {'buy': 1},
                               {'product': 'C24-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3},
                               {'product': 'C01-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3},
                               {'product': 'C02-USD', 'buy': True, 'stop': 0.9, 'target': 1.3},
                               {'product': 'C04-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3},
                               {'product': 'C05-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3},
                               {'product': 'C06-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3}]})
TP = {'own_trades': True}
CMD = dict(TP, backend='command', auth='cli', command=[FAKE_CMD, '{prompt}', '{decision_file}', '{folder}'])
# (name, decision, rc, enabled, picks, windows, extra agent keys, files before, fake stdout, --due)
cases = [('good', good, '0', True, True, None),
         ('outside_window', good, '0', True, True, [['09:00', '10:00'], ['13:30', '16:00']]),
         ('inside_window', good, '0', True, True, [['21:00', '22:00']]),
         ('end_excluded', good, '0', True, True, [['21:00', '21:45']]),
         ('tp_good', plan, '0', True, True, [['21:30', '22:00']], TP, None, '{"result": "ok", "total_cost_usd": 0.4213}'),
         ('tp_side', plan.replace('"long"', '"short"'), '0', True, True, None, TP),
         ('tp_schema', plan.replace('trade_plan/1', 'pick_review/1'), '0', True, True, None, TP),
         ('tp_no_picks', plan, '0', True, False, None, TP),
         ('tp_review_point', good, '0', True, True, None, TP, None, None, False, 'pick_review'),
         ('review_tp_point', good, '0', True, True, None, {}, None, None, False, 'trade_plan'),
         ('tp_killed', plan, '0', True, True, None, TP, {'agent/KILL': '  \nstop now: losing\nmore\n'}),
         ('tp_killed_empty', plan, '0', True, True, None, TP, {'agent/KILL': ''}),
         ('tp_cost_cap', plan, '0', True, True, None, dict(TP, max_cost_usd_per_day=2),
          {'agent/2026-11-24/costs.jsonl': '{"cost_usd": 1.5}\nbad\n{"cost_usd": 0.75}\n'}),
         ('tp_under_cap', plan, '0', True, True, None, dict(TP, max_cost_usd_per_day=2),
          {'agent/2026-11-24/costs.jsonl': '{"cost_usd": 1.5}\n'}, '{"total_cost_usd": 0.1}'),
         ('tp_not_due', plan, '0', True, True, None, dict(TP, every_min=20),
          {'agent/2026-11-24/decisions.jsonl': '{"time": "2026-11-24T21:30:00", "point": "trade_plan", "status": "applied"}\n'},
          None, True),
         ('tp_due', plan, '0', True, True, None, dict(TP, every_min=15),
          {'agent/2026-11-24/decisions.jsonl': '{"time": "2026-11-24T21:30:00", "point": "trade_plan", "status": "applied"}\n'},
          None, True),
         ('tp_command_file', plan, '0', True, True, None, CMD),
         ('tp_command_stdout', plan, '0', True, True, None, dict(CMD, reply='stdout')),
         ('tp_command_none', plan, '0', True, True, None, dict(TP, backend='command', auth='cli')),
         ('tp_failed', plan, '2', True, True, None, TP),
         ('schema', good.replace('pick_review/1', 'pick/2'), '0', True, True, None),
         ('not_listed', good.replace('"product": "BBB-USD"', '"product": "ZZZ-USD"'), '0', True, True, None),
         ('bad_keep', good.replace('["AAA-USD"]', '["QQQ-USD"]'), '0', True, True, None),
         ('no_decision', 'NONE', '0', True, True, None),
         ('failed_run', good, '3', True, True, None),
         ('off', good, '0', False, True, None),
         ('no_picks', good, '0', True, False, None)]

# 11/25: the feedback inputs, lessons, the today list and the nightly review (agent_feedback_test.py has the spec)
lplan = json.loads(plan)
lplan['entries'] += [{'product': 'ddd', 'buy': 1, 'stop': 0.9, 'target': 1.3, 'reason': 'owner list'}]
lplan['lessons'] = [{'kind': 'news', 'product': 'aaa', 'text': ' Héllo listing '}, {'kind': 'x', 'text': 'two'},
                    {'text': ''}, {'product': 'bad coin', 'text': 'three'}, {'text': '4'}, {'text': '5'}, {'text': '6'}]
lplan = json.dumps(lplan)
tune = json.dumps({'schema': 'nightly_tune/1', 'day': '2026-11-24', 'side': 'long', 'reason': 'two losses',
                   'proposals': [{'setting': 'max_risk_per_trade', 'value': 50, 'reason': 'smaller'},
                                 {'setting': 'max_open_positions', 'value': 2.5, 'reason': 'fewer'},
                                 {'setting': 'min_depth_usd', 'value': 30000.0},
                                 {'setting': 'max_spread_pct', 'value': 0.1}, {'setting': 'maker_fee_pct', 'value': 0.1},
                                 {'setting': 'goal_trades_per_day', 'value': True}, 'x'],
                   'lessons': [{'kind': 'lesson', 'product': 'C01-USD', 'text': 'stop chasing'}]})
FEED = {'screeners/cip/trader/cip_trader_trades.csv':
        'Day,Product,Entry,Exit_Mode,Result,Net,Net_Pct,Fees,Cost,Avg_Buy,Avg_Sell,Exits\n' +
        ''.join('2026-11-%02d,C%02d-USD,full,t1,%s,%s,0.01,1.25,500,1.5,1.6,"stop, t1"\n' % (d, d, 'Win' if d % 3 else 'Loss',
                                                                                          '%.3f' % ((d % 3 - 1) * 7.125))
                for d in range(10, 25)) + 'bad,row\n',
        'agent/2026-11-23/costs.jsonl': '{"cost_usd": 0.333}\n',
        '../../var/oca_news/2026-11-23.jsonl': json.dumps({'time': '2026-11-23T10:00:00Z', 'title': 'AAA old', 'products': ['AAA-USD'],
                                                           'tone': 'bullish', 'url': 'u', 'weight': 2}) + '\n',
        '../../var/oca_news/2026-11-24.jsonl': ''.join(json.dumps({'time': '2026-11-24T%02d:00:00Z' % h, 'title': 'AAA %d' % h,
                                                                   'products': ['AAA-USD', 'C03-USD'], 'tone': 'mixed', 'tags': ['t']}) + '\n'
                                                       for h in range(7)) + 'not json\n' +
        json.dumps({'time': '2026-11-24T12:00:00Z', 'title': 'DDD news', 'products': ['DDD-USD']}) + '\n',
        '../../var/oca_agent_learning/lessons.jsonl': '{"core": "other", "text": "older lesson"}\n',
        'etc/today_list.json': json.dumps({'source': 'file:etc/today.txt', 'max': 3}),
        'etc/today.txt': '# owner\nddd\nAAA-USD # dup of a pick\nnot a coin\nEEE\nFFF-USD\n'}
TUNE_PRE = dict(FEED, **{'trading/trade_settings_winter.json': json.dumps({'max_risk_per_trade': 100, 'max_open_positions': 2}, indent=1)})
cases += [('tp_feedback', lplan, '0', True, True, None, TP, FEED),
          ('tp_feedback_json_list', lplan, '0', True, True, None, TP,
           dict(FEED, **{'etc/today_list.json': json.dumps({'source': 'file:etc/today.json'}),
                         'etc/today.json': json.dumps({'tickers': ['ddd', 'zzz-usdc', 5]})})),
          ('tune_off', tune, '0', True, True, [['09:00', '10:00']], TP, TUNE_PRE, None, False, 'nightly_tune'),
          ('tune_self', tune, '0', True, True, None, TP, dict(TUNE_PRE, **{'etc/agent_self_tune.on': ''}), None, False, 'nightly_tune'),
          ('tune_not_due', tune, '0', True, True, None, TP,
           dict(TUNE_PRE, **{'agent/2026-11-24/decisions.jsonl': '{"time": "2026-11-24T00:01:00", "point": "nightly_tune", "status": "applied"}\n'}),
           None, True, 'nightly_tune'),
          ('tune_schema', tune.replace('nightly_tune/1', 'trade_plan/1'), '0', True, True, None, TP, TUNE_PRE, None, False, 'nightly_tune'),
          ('tune_review_core', tune, '0', True, True, None, {}, None, None, False, 'nightly_tune')]
# 12/21 (owner: "out of the box thinking"): the research inputs (books_scoreboard.json, entry_levels_review.json,
# experiments.jsonl, my_learning.jsonl) and a plan's experiments into agent/experiments.jsonl
rplan = json.loads(lplan)
rplan['experiments'] = [{'name': 'fade %d' % i, 'hypothesis': 'h' * 700, 'how': 'limit', 'status': 'open', 'n': 3}
                        for i in range(11)] + ['x', {'name': 5}, {'result': 'Héllo'}]
rplan = json.dumps(rplan)
WB = '../../trading/coinbase/virtual_winter/'
RESEARCH = dict(FEED, **{
    '../../var/oca_scoreboard/books.json': json.dumps({'ai': {'virtual': {'net': 1.5}}, 'public': {'virtual_tam': {'net': -2}}}),
    '../../var/oca_agent_learning/lessons.jsonl': '{"core":"other","text":"theirs"}\n' +
    ''.join('{"time":"t%d","core":"ai","kind":"lesson","text":"mine %d"}\n' % (i, i) for i in range(3)),
    WB + '2026-11-23.jsonl': '{"event":"closed","setup":"trend_short","net":-1.255}\n{"event":"opened"}\nbad\n'
                             '{"event":"closed","setup":"funding_short","net":2.5}\n',
    WB + '2026-11-24.jsonl': '{"event":"closed","setup":"trend_short","net":3}\n{"event":"closed","net":"x"}\n',
    WB + 'account.json': '{}',
    'trading/coinbase/virtual_winter/2026-11-24.jsonl': '{"event":"closed","setup":"ai_short","net":-0.5}\n'
                                                       '{"event":"closed","net":0.25}\n',
    'agent/experiments.jsonl': ''.join('{"time":"t","name":"old %d"}\n' % i for i in range(85)),
    'agent/2026-11-23/decisions.jsonl':
        json.dumps({'time': '2026-11-23T10:00:00', 'point': 'trade_plan', 'status': 'applied',
                    'entries': [{'product': 'AAA-USD', 'buy': 0.64, 'stop': 0.6, 'target': 0.7},
                                {'product': 'BBB-USD', 'side': 'short', 'sell': 2.6, 'stop': 2.8, 'target': 2.2},
                                {'product': 'C03-USD', 'buy': 1, 'stop': 0.9, 'target': 1.5}, {'product': 'X'}]}) + '\n' +
        json.dumps({'time': '2026-11-23T10:05:00', 'point': 'trade_plan',
                    'entries': [{'product': 'AAA-USD', 'buy': 0.64, 'stop': 0.6, 'target': 0.7}]}) + '\n' +
        json.dumps({'time': '2026-11-23T10:05:00', 'point': 'pick_review', 'entries': []}) + '\n',
    'agent/2026-11-24/decisions.jsonl':
        json.dumps({'time': '2026-11-24T09:00:00', 'point': 'trade_plan', 'status': 'refused',
                    'entries': [{'product': 'AAA-USD', 'buy': 0.5, 'stop': 0.45, 'target': 0.9},
                                {'product': 'C04-USD', 'buy': 2, 'stop': 1.98, 'target': 2.2}, {'product': 'AAA-USD', 'buy': 0.66, 'stop': 0.5, 'target': 0.661}]}) + '\n'})
CANDLES = '../../var/oca_market/candles/FIVE_MINUTE/'
for day, h0 in (('2026-11-23', 14), ('2026-11-24', 14)):
    for prod, base in (('AAA-USD', 0.66), ('BBB-USD', 2.55), ('C04-USD', 2.05)):
        RESEARCH[CANDLES + day + '/' + prod + '.jsonl'] = ''.join(
            json.dumps({'start': '%sT%02d:%02d:00Z' % (day, h0 + k // 12, k % 12 * 5), 'open': base,
                        'high': round(base * (1 + 0.004 * (k % 7)), 6), 'low': round(base * (1 - 0.006 * (k % 9)), 6),
                        'close': round(base * (1 + 0.001 * (k % 5)), 6)}) + '\n' for k in range(0, 90, 3)) + 'bad\n'
cases += [('tp_research', rplan, '0', True, True, None, dict(TP, web_search=True), RESEARCH),
          ('tp_research_none', lplan, '0', True, True, None, TP, dict(FEED, **{'agent/experiments.jsonl': ''}))]
ROWS = """
import csv, json, os, sys
from oca_cores import agent, registry
root = os.path.join(sys.argv[1], 'cores', 'ai')
base = list(csv.DictReader(open(os.path.join(root, 'screeners', 'cip', 'reports', 'cip_daytrade_top10.csv'), newline='')))
cfg = agent.agent_config(registry.resolve('ai')[2])
print(json.dumps(agent.plan_rows(root, '2026-11-24', cfg, base)))
"""


def js(x):
    try:
        return json.loads(x)
    except ValueError:
        return x


bad = 0
for case in cases:
    name, dec, rc, enabled, picks, windows = case[:6]
    extra, pre, fake_out, due, point = (list(case[6:]) + [None, None, None, False, None][len(case) - 6:])[:5]
    outs = {}
    for side in ('py', 'cpp'):
        main = os.path.join(a.dir, name, side)
        make(main, enabled, picks, windows, extra, pre)
        env = {k: v for k, v in os.environ.items() if k not in ('OCA_CORE', 'OCA_CORE_MAIN_DATA')}
        env.update(OCA_DATA=main, OCA_AGENT_CLAUDE=FAKE, FAKE_DECISION=dec, FAKE_RC=rc,
                   FAKE_REPLY=(extra or {}).get('reply', 'file'))
        if fake_out:
            env['FAKE_STDOUT'] = fake_out
        opts = (['--due'] if due else []) + (['--point', point] if point else [])
        if side == 'py':
            r = subprocess.run([sys.executable, '-m', 'oca_cores.agent', 'run', '--core', 'ai', '--at', AT] + opts, cwd=a.public,
                               env=dict(env, PYTHONPATH=a.public, OCA_AGENT_PROMPTS=os.path.join(a.public, 'oca_cores', 'prompts')),
                               capture_output=True, text=True)
        else:
            r = subprocess.run([a.bin, 'agent', '--core', 'ai', '--at', AT] + opts, env=env, capture_output=True, text=True)
        d = os.path.join(main, 'cores', 'ai', 'agent', '2026-11-24')
        files = {}
        for fn in ('pick_review_2145.context.json', 'trade_plan_2145.context.json', 'trade_plan_2145.json', 'decisions.jsonl',
                   'runs.log', 'costs.jsonl', 'nightly_tune_2145.context.json', 'nightly_tune_2145.json', 'self_tune.jsonl'):
            p = os.path.join(d, fn)
            if os.path.exists(p):
                txt = open(p).read()
                files[fn] = [js(x) for x in txt.splitlines() if x.strip()] if fn.endswith('l') or fn.endswith('log') else json.loads(txt)
        ind = os.path.join(d, 'inputs')
        if os.path.isdir(ind):
            files['inputs'] = {n: open(os.path.join(ind, n)).read() for n in sorted(os.listdir(ind))}
        if 'self_tune.jsonl' in files:      # the backups' paths differ in the side's folder only
            files['self_tune.jsonl'] = json.loads(json.dumps(files['self_tune.jsonl']).replace(main, 'MAIN'))
        for rel in ('var/oca_agent_learning/lessons.jsonl', 'cores/ai/agent/experiments.jsonl', 'cores/ai/etc/today_list.txt', 'cores/ai/trading/trade_settings.json',
                    'cores/ai/trading/trade_settings_winter.json'):
            p = os.path.join(main, rel)
            if os.path.exists(p):           # today_list.txt: its first line has the wall clock time
                files[rel] = open(p).read().split('\n', 1)[1] if rel.endswith('.txt') else open(p).read()
        tr = os.path.join(main, 'cores', 'ai', 'trading')
        files['backups'] = sorted(n for n in os.listdir(tr) if '.bak_self_tune_' in n) if os.path.isdir(tr) else []
        if side == 'py':
            rr = subprocess.run([sys.executable, '-c', ROWS, main], cwd=a.public, env=dict(env, PYTHONPATH=a.public),
                                capture_output=True, text=True)
        else:
            rr = subprocess.run([a.bin, 'agent-rows', '--core', 'ai', '--at', AT], env=env, capture_output=True, text=True)
        files['plan_rows'] = (rr.returncode, json.loads(rr.stdout or 'null'))
        outs[side] = (r.returncode, json.loads(r.stdout or 'null'), files)
    same = outs['py'] == outs['cpp']
    if not same:
        bad += 1
        print('  %s differs\n    python: %s\n    c++:    %s' % (name, json.dumps(outs['py'])[:900], json.dumps(outs['cpp'])[:900]))
    print('%s: %s  %s' % (name, 'equal' if same else 'DIFFER', json.dumps(outs['py'][1])[:140]))
print('agent parity: %d case(s) differ' % bad)
sys.exit(1 if bad else 0)
