#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
agent_shorts_test.py: the 12/09 AI shorts in cpp/bin/oca_cores agent (cpp/oca_cores/agent.h) and, with --public, the
same runs of oca_public's python3 -m oca_cores.agent, whose records and contexts must be the same JSON. A policy core
with a stand-in for claude:
  - ai_shorts off: a short entry left out with a note, side "both" refused
  - ai_shorts on: the context has short_products (the perpetual coins of the futures file) and short_book; a short
    {sell, stop, target, dollars, hold_hours} kept, a cover kept, a short on a coin with no perpetual, a short with its
    prices the wrong way round and bad dollars / hold_hours left out with notes; longs as before; plan rows skip shorts
  - closed AI shorts of the short book written once into the shared lessons as outcomes (side short)
  - the self-tune never changes ai_shorts

  agent_shorts_test.py --dir SCRATCH [--bin cpp/bin/oca_cores] [--public <oca_public python/ folder>]

Writes only under SCRATCH. Exit 0 = all passed.
"""

import argparse
import datetime
import json
import os
import shutil
import subprocess
import sys
from zoneinfo import ZoneInfo

HERE = os.path.dirname(os.path.abspath(__file__))
ap = argparse.ArgumentParser()
ap.add_argument('--dir', required=True)
ap.add_argument('--bin', default=os.path.join(HERE, '../../cpp/bin/oca_cores'))
ap.add_argument('--public', default=None)
a = ap.parse_args()
shutil.rmtree(a.dir, ignore_errors=True)
os.makedirs(a.dir)
FAKE = os.path.join(a.dir, 'fake_claude.py')
open(FAKE, 'w').write('''#!/usr/bin/env python3
import os, re, sys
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


ET = ZoneInfo('America/New_York')
today = datetime.datetime.now(ET).date()
day = today.isoformat()


def make(side):
    main = os.path.join(a.dir, side, 'main')
    root = os.path.join(main, 'cores', 'ai')

    def W(rel, text, base=root):
        p = os.path.join(base, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, 'w').write(text)
    json.dump({'state': 'winter'}, open(os.path.join(main, 'var', 'oca_market', 'regime.json'), 'w')) \
        if os.makedirs(os.path.join(main, 'var', 'oca_market'), exist_ok=True) is None else None
    W('cores/registry.json', json.dumps({'version': 1, 'production': 'public', 'cores': {'public': {}, 'ai': {}}}), main)
    W('core.json', json.dumps({'name': 'ai', 'run_mode': 'virtual', 'agent': {
        'enabled': True, 'own_trades': True, 'timeout_sec': 60, 'windows': [['00:00', '23:59', 1]]}}))
    W('screeners/cip/reports/cip_daytrade_top10.csv', 'Product,Day_Trade_Score,Buy_Start,Stop_Exit,Sell_Target_1\nAAA-USD,60,1,0.9,1.3\n')
    W('trading/trade_settings.json', json.dumps({'ai_no_rules': True}, indent=1))
    W('trading/coinbase/virtual/account.json', json.dumps({'start_cash': 50000, 'cash': 49000, 'positions': {}}))
    W('etc/agent_policy.on', '')
    W('etc/agent_self_tune.on', '')
    W('etc/agent_self_tune_any.on', '')
    fut = ''.join(json.dumps({'timestamp_utc': '%sT12:00:00Z' % day, 'root': r, 'perpetual': True, 'funding_rate': 0.00001}) + '\n'
                  for r in ('BTC', 'ETH', 'CDEX'))
    fut += json.dumps({'timestamp_utc': '%sT12:00:00Z' % day, 'root': 'SOL', 'perpetual': True, 'trading_disabled': True}) + '\n'
    W('var/oca_market/futures/%s.jsonl' % day, fut, main)
    book = os.path.join('trading', 'coinbase', 'virtual_winter')
    W(os.path.join(book, 'account.json'), json.dumps({'created': '', 'start_cash': 25000.0, 'cash': 24000.0, 'positions': {
        'ETH-USD': {'product': 'ETH-USD', 'setup': 'ai_short', 'side': 'short', 'entry': 3000.0},
        'BTC-USD': {'product': 'BTC-USD', 'setup': 'trend_short', 'side': 'short', 'entry': 90000.0}}}, indent=1))
    W(os.path.join(book, day + '.jsonl'),
      json.dumps({'time': day + 'T08:00:00', 'event': 'closed', 'product': 'BTC-USD', 'setup': 'ai_short', 'side': 'short',
                  'how': 'target', 'entry': 91000.5, 'price': 90000.0, 'net': 15.257}) + '\n' +
      json.dumps({'time': day + 'T08:10:00', 'event': 'closed', 'product': 'ETH-USD', 'setup': 'trend_short', 'net': -3.0}) + '\n')
    return main, root


def run(side, main, at, decision):
    env = {k: v for k, v in os.environ.items() if k not in ('OCA_CORE', 'OCA_CORE_MAIN_DATA')}
    env.update(OCA_DATA=main, OCA_AGENT_CLAUDE=FAKE, FAKE_DECISION=json.dumps(decision), OCA_TRADER_BIN='/nonexistent',
               OCA_AGENT_PROMPTS=os.path.join(HERE, '../../cpp/oca_cores/prompts'))
    if side == 'cpp':
        cmd = [a.bin, 'agent', '--core', 'ai', '--point', 'trade_plan', '--at', at]
    else:
        env['PYTHONPATH'] = os.path.abspath(a.public)
        cmd = [sys.executable, '-m', 'oca_cores.agent', 'run', '--core', 'ai', '--point', 'trade_plan', '--at', at]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True)
    return json.loads(r.stdout or 'null') or {'rc': r.returncode, 'err': r.stderr[-300:]}


def set_shorts(root, on):
    p = os.path.join(root, 'trading', 'trade_settings.json')
    s = json.load(open(p))
    s['ai_shorts'] = on
    open(p, 'w').write(json.dumps(s, indent=1))


plan = {'schema': 'trade_plan/1', 'day': day, 'side': 'both', 'reason': 'r',
        'entries': [{'product': 'AAA-USD', 'buy': 1, 'stop': 0.9, 'target': 1.3},
                    {'product': 'btc-usd', 'side': 'short', 'sell': 90000, 'stop': 92000, 'target': 87000,
                     'dollars': 1500, 'hold_hours': 6, 'reason': 'crowded longs'},
                    {'product': 'ETH-USD', 'side': 'short', 'cover': True, 'reason': 'done'},
                    {'product': 'SOL-USD', 'side': 'short', 'sell': 100, 'stop': 110, 'target': 90},
                    {'product': 'XRP-USD', 'side': 'short', 'sell': 2, 'stop': 2.2, 'target': 1.8},
                    {'product': 'BTC-USD', 'side': 'short', 'sell': 1, 'stop': 2, 'target': 0.5},
                    {'product': 'DOGE-USD', 'side': 'sideways', 'buy': 1, 'stop': 0.9, 'target': 1.1}],
        'settings': [{'setting': 'ai_shorts', 'value': True, 'reason': 'let me short'}]}
sides = ['cpp'] + (['py'] if a.public else [])
recs, ctxs, lessons = {}, {}, {}
for side in sides:
    main, root = make(side)
    r_off = run(side, main, day + 'T09:00:00', plan)
    r_off2 = run(side, main, day + 'T09:01:00', dict(plan, side='long'))
    set_shorts(root, True)
    r_on = run(side, main, day + 'T09:02:00', plan)
    r_on_again = run(side, main, day + 'T09:03:00', dict(plan, settings=[]))
    fold = os.path.join(root, 'agent', day)
    ctx = json.load(open(os.path.join(fold, 'trade_plan_0902.context.json')))
    ctx_off = json.load(open(os.path.join(fold, 'trade_plan_0901.context.json')))
    ls = [json.loads(x) for x in open(os.path.join(main, 'var', 'oca_agent_learning', 'lessons.jsonl'))] \
        if os.path.exists(os.path.join(main, 'var', 'oca_agent_learning', 'lessons.jsonl')) else []
    ts = json.load(open(os.path.join(root, 'trading', 'trade_settings.json')))
    recs[side] = [r_off, r_off2, r_on, r_on_again]
    ctxs[side] = (ctx_off, ctx)
    lessons[side] = ls
    w = side + ': '
    check(r_off.get('status') == 'refused' and r_off.get('why') == 'side must be long', w + 'shorts off: side both refused')
    check(r_off2.get('status') == 'applied' and [e['product'] for e in r_off2['entries']] == ['AAA-USD'] and
          any('shorts are off for this core (ai_shorts)' in n for n in r_off2['notes']), w + 'shorts off: a short left out with a note')
    check('short_products' not in ctx_off and 'short_book' not in ctx_off, w + 'shorts off: no short context')
    check(ctx.get('short_products') == ['BTC-USD', 'ETH-USD'], w + 'short_products: the live perpetuals only')
    sb = ctx.get('short_book') or {}
    check(list(sb.get('positions', {})) == ['ETH-USD'] and [c['product'] for c in sb.get('closed', [])] == ['BTC-USD'] and
          sb.get('cash') == 24000.0, w + 'short_book: the AI shorts only, open and closed')
    es = {e['product']: e for e in r_on.get('entries', [])}
    check(r_on.get('status') == 'applied' and sorted(es) == ['AAA-USD', 'BTC-USD', 'ETH-USD'], w + 'shorts on: the long, a short and a cover kept')
    check(es.get('BTC-USD') == {'product': 'BTC-USD', 'side': 'short', 'sell': 90000.0, 'stop': 92000.0, 'target': 87000.0,
                                'reason': 'crowded longs', 'dollars': 1500.0, 'hold_hours': 6.0}, w + 'the short entry as kept')
    check(es.get('ETH-USD') == {'product': 'ETH-USD', 'side': 'short', 'cover': True, 'reason': 'done'}, w + 'the cover as kept')
    notes = ' | '.join(r_on.get('notes', []))
    check('SOL-USD short left out: no Coinbase perpetual future' in notes and 'XRP-USD short left out: no Coinbase perpetual' in notes and
          'BTC-USD listed twice' in notes and 'DOGE-USD left out: side must be long or short' in notes, w + 'bad shorts left out with notes')
    check(ts.get('ai_shorts') is True and ts.get('ai_no_rules') is True, w + 'the self-tune left ai_shorts as the owner set it')
    st = (r_off.get('self_tune') or {}) if r_off.get('status') == 'applied' else (r_on.get('self_tune') or {})
    check(any('ai_shorts' in json.dumps(x) for x in st.get('ignored', [])) or not st, w + 'ai_shorts never self-tuned')
    oc = [l for l in ls if l.get('kind') == 'outcome' and l.get('side') == 'short']
    check(len(oc) == 1 and oc[0]['product'] == 'BTC-USD' and oc[0]['result'] == 'Win' and oc[0]['net'] == 15.26 and
          oc[0]['text'] == 'BTC-USD short Win: sold 91000.5, covered 90000, net 15.26 (target)', w + 'a closed AI short written once as an outcome')
if a.public:
    def strip(r):
        return {k: v for k, v in r.items() if k not in ('cost_usd',)}
    check([strip(r) for r in recs['cpp']] == [strip(r) for r in recs['py']], 'the records are the same on both sides')
    norm = lambda c: {k: v for k, v in c.items()}
    check(ctxs['cpp'][1].get('short_products') == ctxs['py'][1].get('short_products') and
          ctxs['cpp'][1].get('short_book') == ctxs['py'][1].get('short_book') and
          ctxs['cpp'][1].get('your_settings') == ctxs['py'][1].get('your_settings'), 'the short contexts are the same')
    check(lessons['cpp'] == lessons['py'], 'the shared lessons are the same')
    if [strip(r) for r in recs['cpp']] != [strip(r) for r in recs['py']]:
        for x, y in zip(recs['cpp'], recs['py']):
            if strip(x) != strip(y):
                print('  cpp', json.dumps(x)[:600])
                print('  py ', json.dumps(y)[:600])
print('agent shorts: %s' % ('all passed' if not bad else '%d failed' % bad))
sys.exit(1 if bad else 0)
