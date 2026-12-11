#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
feeds_parity.py: oca_prod's C++ journal, settings history and realtime event feeds (cpp/bin/oca_feed journal |
settings | realtime) against oca_public's oca_db feeds on the same data root: a recorded trader ledger (refusals, fills),
a validation day with winners never entered, product snapshots (24h moves past 10/20/30%, a listing, status changes),
manager histories, and settings files changed between two runs (a key file left out). The feed files compared byte for
byte (time_us and snap_time, the wall clock, left out).

  feeds_parity.py --public <oca_public python/ folder> --dir SCRATCH --ledger LEDGER.jsonl --validation CIP_VALIDATION.csv
                  [--history manager/history.jsonl ...]

Writes only under SCRATCH. Exit 0 = equal.
"""

import argparse
import csv
import datetime
import json
import os
import re
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--ledger', required=True)
ap.add_argument('--validation', required=True)
ap.add_argument('--history', nargs='*', default=[])
ap.add_argument('--losses', default=None, help='a loss review file (trading/coinbase/virtual/losses/<day>.jsonl) for the journal')
ap.add_argument('--futures-ledger', default=None, help='a shorts ledger (trading/coinbase/virtual_futures/<day>.jsonl)')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_feed'))
a = ap.parse_args()
os.environ['OCA_PUBLIC_FRAGMENTS'] = 'off'
sys.path.insert(0, a.public)
shutil.rmtree(a.dir, ignore_errors=True)
PY, CP = os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp')
DAY = '2026-11-18'
for k in ('OCAvar', 'OCAetc', 'OCAtrading', 'OCAscreeners', 'OCA_CORE', 'OCA_CORE_MAIN_DATA'):
    os.environ.pop(k, None)
os.environ['OCA_NODE'] = 'testnode'


def put(root, rel, text):
    p = os.path.join(root, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, 'w').write(text)


ledger_text = open(a.ledger).read()
products_led = {json.loads(x).get('product') for x in ledger_text.splitlines() if x.strip()} - {None}
val = list(csv.DictReader(open(a.validation)))
cols = list(val[0].keys())
for i, r in enumerate(val):   # winners: some traded coins, some never entered
    r['Trading_Day'] = DAY
    if i % 2 == 0:
        r['Outcome'], r['Net_Pct'] = 'Win', '0.0123'
if products_led:
    extra = dict(val[0], Product=sorted(products_led)[0], Outcome='Win', Net_Pct='0.02')
    val.append(extra)
snap = []
t0 = datetime.datetime(2026, 11, 18, 5, 0, tzinfo=datetime.timezone.utc)
for k in range(8):
    ts = (t0 + datetime.timedelta(hours=k)).strftime('%Y-%m-%dT%H:%M:%SZ')
    for pid, chs in (('AAA-USD', [5, 12, 21, 31, 18, 9, 33, 4]), ('BBB-USD', [-3, -11, -25, -9, -31, -2, 0, 1]),
                     ('CCC-USD', [None, 1, float('nan'), 2, 3, 4, 5, 6])):
        snap.append({'product_id': pid, 'price': 1.5 + k, 'change_24h_pct': chs[k], 'status': 'online' if k != 5 or pid != 'AAA-USD' else 'offline',
                     'trading_disabled': k == 6 and pid == 'BBB-USD', 'cancel_only': False, 'limit_only': False, 'post_only': False,
                     'new': pid == 'CCC-USD', 'timestamp_utc': ts})
for root in (PY, CP):
    put(root, 'trading/coinbase/virtual/%s.jsonl' % DAY, ledger_text)
    with open(os.path.join(a.dir, 'v.csv'), 'w') as vf:
        w = csv.DictWriter(vf, fieldnames=cols, lineterminator='\n')
        w.writeheader()
        for r in val:
            w.writerow(r)
    put(root, 'screeners/cip/validation/cip_validation_%s.csv' % DAY, open(os.path.join(a.dir, 'v.csv')).read())
    put(root, 'var/oca_market/products/%s.jsonl' % DAY, ''.join(json.dumps(r, allow_nan=True) + '\n' for r in snap))
    for i, h in enumerate(a.history):
        recs = [json.loads(x) for x in open(h) if x.strip()]
        shift = datetime.datetime(2026, 11, 18, 12, 0).timestamp() - recs[0].get('start', 0) if recs and 'start' in recs[0] else 0
        out = ''
        for r in recs:
            if 'start' in r:
                r = dict(r, start=r['start'] + shift, end=r['end'] + shift)
            out += json.dumps(r) + '\n'
        out += json.dumps({'job': 'cip', 'slot': 1795000000.0, 'skipped': 'paused: by hand'}) + '\n'
        put(root, 'var/%s/history.jsonl' % ['oca_cip_manager', 'oca_trader_manager/coinbase/virtual', 'oca_hold_manager/tam'][i % 3], out)
    put(root, 'var/oca_db/cip/history.jsonl', '{"start": 1}\n')          # not a manager: left out
    put(root, 'trading/trade_settings.json', json.dumps({'maker_fee_pct': 0.4, 'mode': 'virtual', 'tiers': {'a': 1, 'b': [1, 2]}}, indent=1))
    put(root, 'etc/oca_cip_manager.json', json.dumps({'cadence_min': 15}))
    put(root, 'etc/oca_hold_manager/tam.json', json.dumps({'every_min': 60}))
    put(root, 'etc/coinbase_api_key.json', json.dumps({'api_key': 'never read'}))
    put(root, 'cores/registry.json', json.dumps({'version': 1, 'production': 'public', 'cores': {'public': {}}}, indent=2, sort_keys=True) + '\n')
    put(root, 'cores/dev1/core.json', json.dumps({'name': 'dev1', 'run_mode': 'virtual'}))

from oca_db.feeds import journal, realtime, settings  # noqa: E402
if a.losses:
    for root in (PY, CP):
        put(root, 'trading/coinbase/virtual/losses/%s.jsonl' % DAY, open(a.losses).read())

TIME = re.compile(r'"(time_us)": \d+|"snap_time": "[^"]*"')
bad = 0


def norm(path):
    return TIME.sub(lambda m: '"%s": T' % (m.group(1) or 'snap_time'), open(path).read()) if os.path.exists(path) else '<missing>'


def same(what, x, y):
    global bad
    if x == y:
        print('%s: equal (%d bytes)' % (what, len(x)))
        return
    bad += 1
    xl, yl = x.splitlines(), y.splitlines()
    for k in range(max(len(xl), len(yl))):
        p = xl[k] if k < len(xl) else '<none>'
        q = yl[k] if k < len(yl) else '<none>'
        if p != q:
            print('%s differs at line %d\n  python: %s\n  c++:    %s' % (what, k + 1, p[:400], q[:400]))
            return


def run_both(kind, extra=()):
    os.environ.update(OCA_DATA=PY, OCAdata=PY)
    d = datetime.date.fromisoformat(DAY)
    if kind == 'journal':
        journal.feed_day(d, 'virtual', 'public')
    elif kind == 'realtime':
        realtime.feed_day(d, 'public')
    else:
        settings.feed_day(d)
    got = subprocess.run([a.bin, kind, '--day', DAY] + list(extra), capture_output=True, text=True,
                         env=dict(os.environ, OCA_DATA=CP, OCAdata=CP))
    if got.returncode:
        print('c++ %s: %s' % (kind, got.stderr.strip()))
    rel = 'var/oca_db/%s/%s.jsonl' % (kind, DAY)
    same('%s feed' % kind, norm(os.path.join(PY, rel)), norm(os.path.join(CP, rel)))


run_both('journal')
if a.futures_ledger:
    from oca_db.feeds import learn  # noqa: E402
    for root in (PY, CP):
        put(root, 'trading/coinbase/virtual_futures/%s.jsonl' % DAY, open(a.futures_ledger).read())
    os.environ.update(OCA_DATA=PY, OCAdata=PY)
    learn.feed_futures_day(os.path.join(PY, 'trading/coinbase/virtual_futures/%s.jsonl' % DAY), 'coinbase', 'public')
    journal.feed_day(datetime.date.fromisoformat(DAY), 'virtual_futures', 'public')
    for args in (['learn', '--day', DAY, '--mode', 'virtual_futures'], ['journal', '--day', DAY, '--mode', 'virtual_futures']):
        got = subprocess.run([a.bin] + args, capture_output=True, text=True, env=dict(os.environ, OCA_DATA=CP, OCAdata=CP))
        if got.returncode:
            print('c++ %s: %s' % (args[0], got.stderr.strip()))
    for kind in ('learn', 'journal'):
        rel = 'var/oca_db/%s/%s.jsonl' % (kind, DAY)
        same('%s feed with the shorts' % kind, norm(os.path.join(PY, rel)), norm(os.path.join(CP, rel)))
run_both('realtime')
run_both('settings')
for root in (PY, CP):    # change two files, add one, then the second settings run
    put(root, 'trading/trade_settings.json', json.dumps({'maker_fee_pct': 0.25, 'mode': 'virtual', 'tiers': {'b': [1, 2], 'a': 1.0},
                                                         'new_key': None}, indent=1))
    put(root, 'etc/oca_cip_manager.json', json.dumps({'cadence_min': 15}))      # the same text: no snapshot
    put(root, 'etc/oca_news_manager.json', json.dumps({'tasks': []}))
    put(root, 'cores/dev1/core.json', 'not json')
run_both('settings')
for kind in ('journal', 'realtime', 'settings') + (('learn',) if a.futures_ledger else ()):
    got = subprocess.run([os.path.join(os.path.dirname(a.bin), 'oca_db'), '--database', kind, '--day', DAY, '--import-feed'],
                         capture_output=True, text=True, env=dict(os.environ, OCA_DATA=CP, OCAdata=CP))
    chk = subprocess.run([os.path.join(os.path.dirname(a.bin), 'oca_db'), '--database', kind, '--day', DAY, '--check'],
                         capture_output=True, text=True, env=dict(os.environ, OCA_DATA=CP, OCAdata=CP))
    print('%s DB: %s | %s' % (kind, got.stdout.strip().split('\n')[-1][-80:], chk.stdout.strip().replace('\n', '; ')[-120:]))
    if 'errors' in got.stdout and ' 0 errors' not in got.stdout:
        bad += 1
print('feeds parity: %d differ' % bad)
sys.exit(1 if bad else 0)
