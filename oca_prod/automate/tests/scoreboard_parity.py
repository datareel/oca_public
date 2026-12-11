#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
scoreboard_parity.py: cpp/bin/oca_cores scoreboard against oca_public's oca_cores.scoreboard on the same main roots:
a synthetic registry of three cores (40 days each, a promote candidate, a quoted note, a bad row, regime changes),
two AI cores with agent/<day>/costs.jsonl (AI cost, net after it, the auto-kill and its agent/KILL), an
empty one and a copy of production's files (read only). scoreboard.json and the summary line must be equal.

  scoreboard_parity.py --public <oca_public python/ folder> --dir OUT [--data OCA_DATA]

Writes only under OUT. Exit 0 = equal.
"""

import argparse
import datetime
import filecmp
import json
import os
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--data', default=os.environ.get('OCA_DATA', ''))
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_cores'))
a = ap.parse_args()


def days_csv(path, rows):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'w') as f:
        f.write('Day,Trades,Wins,Win_Rate,Net,Fees,Cumulative,Note\n')
        for r in rows:
            f.write(r + '\n')


def synthetic(main):
    os.makedirs(os.path.join(main, 'cores'), exist_ok=True)
    reg = {'version': 1, 'production': 'public', 'cores': {n: {'owner': '', 'node': ''} for n in ('public', 'dev', 'alt', 'ai', 'ai2')}}
    json.dump(reg, open(os.path.join(main, 'cores', 'registry.json'), 'w'), indent=2, sort_keys=True)
    d0 = datetime.date(2026, 10, 1)
    for core, root, bias in (('public', main, -7.3), ('dev', os.path.join(main, 'cores', 'dev'), 4.1),
                             ('alt', os.path.join(main, 'cores', 'alt'), -1.05), ('ai', os.path.join(main, 'cores', 'ai'), 0.3),
                             ('ai2', os.path.join(main, 'cores', 'ai2'), 2.2)):
        rows = []
        for i in range(40):
            d = (d0 + datetime.timedelta(days=i)).isoformat()
            t = (i * 7 + len(core)) % 4
            net = round(bias * t + ((i * 13) % 9 - 4) * 1.37, 2)
            rows.append('%s,%d,%d,,%s,%.2f,,%s' % (d, t, t // 2, net, 0.61 * t, '"AGBRF: 3 entries, guard"' if i == 5 else ''))
        rows.insert(3, 'not a day,1,1,,5,1,,')
        days_csv(os.path.join(root, 'screeners', 'cip', 'trader', 'cip_trader_days.csv'), rows)
    for core, limit in (('ai', 3), ('ai2', 2)):
        root = os.path.join(main, 'cores', core)
        json.dump({'name': core, 'agent': {'enabled': True, 'own_trades': True, 'kill_if_net_negative_days': limit}},
                  open(os.path.join(root, 'core.json'), 'w'))
        for i in range(30, 40):
            d = (d0 + datetime.timedelta(days=i)).isoformat()
            os.makedirs(os.path.join(root, 'agent', d))
            if i == 33:
                continue                       # a day folder without costs
            with open(os.path.join(root, 'agent', d, 'costs.jsonl'), 'w') as f:
                f.write('{"cost_usd": %s}\nnot json\n[1]\n{"cost_usd": true}\n{"cost_usd": 0.1234}\n' % (0.31 * (i % 5) + (40.07 if core == 'ai2' else 0.07)))
        os.makedirs(os.path.join(root, 'agent', 'notes'))
    os.makedirs(os.path.join(main, 'var', 'oca_market'), exist_ok=True)
    with open(os.path.join(main, 'var', 'oca_market', 'regime_history.jsonl'), 'w') as f:
        for d, s in (('2026-10-01', 'bull'), ('2026-10-12', 'bear'), ('2026-10-20', 'winter'), ('2026-10-22', 'oops')):
            f.write(json.dumps({'last_date': d, 'state': s}) + '\n')
        f.write('not json\n')
        f.write(json.dumps({'last_date': '2026-10-23', 'state': 'winter'}) + '\n')
    json.dump({'state': 'winter'}, open(os.path.join(main, 'var', 'oca_market', 'regime.json'), 'w'))
    # books (--books, 11/30): spot accounts with priced, unpriced and dust positions, a futures account with a dict
    # position, a hold account, a torn and a non-dict account file
    def acct(root, book, body):
        d = os.path.join(root, 'trading', 'coinbase', book)
        os.makedirs(d, exist_ok=True)
        with open(os.path.join(d, 'account.json'), 'w') as f:
            f.write(body if isinstance(body, str) else json.dumps(body))
    acct(main, 'virtual', {'start_cash': 10000, 'cash': 8123.456, 'positions': {'ZEC-USD': 3.25, 'O-USD': 4.5e-13, 'SUP-USD': 120.5},
                           'last': {'ZEC-USD': {'price': 411.37}, 'O-USD': {'price': 1.0}}})
    acct(main, 'virtual_futures', {'start_cash': 10000.0, 'cash': 9871.13, 'positions': {'BIP-20DEC30-CDE': {'contracts': -2, 'avg': 62000}}})
    acct(main, 'virtual_tam', {'start_cash': 25000, 'cash': 22500.5, 'positions': {'BTC-USD': 0.04}, 'last': {'BTC-USD': {'price': 61234.5}}})
    acct(os.path.join(main, 'cores', 'dev'), 'virtual', {'start_cash': 50000, 'cash': 50310.017, 'positions': {}})
    acct(os.path.join(main, 'cores', 'dev'), 'virtual_fam', '{"start_cash": 25000, "cash": ')
    acct(os.path.join(main, 'cores', 'ai'), 'virtual', '[1, 2]')
    acct(os.path.join(main, 'cores', 'ai'), 'virtual_futures', {'start_cash': True, 'cash': 'x', 'positions': {'ETP-20DEC30-CDE': {'contracts': 0}}})


def empty(main):
    os.makedirs(main, exist_ok=True)


def production(main):
    src = a.data
    shutil.copytree(os.path.join(src, 'cores'), os.path.join(main, 'cores'),
                    ignore=lambda d, names: [n for n in names if n not in ('registry.json', 'core.json', 'screeners', 'cip',
                                                                           'trader', 'cip_trader_days.csv')
                                             and not os.path.isdir(os.path.join(d, n)) or n in ('logs', 'proc', 'var', 'trading')])
    days_src = os.path.join(src, 'screeners', 'cip', 'trader', 'cip_trader_days.csv')
    if os.path.exists(days_src):
        days_csv(os.path.join(main, 'screeners', 'cip', 'trader', 'cip_trader_days.csv'), [])
        shutil.copy(days_src, os.path.join(main, 'screeners', 'cip', 'trader', 'cip_trader_days.csv'))
    os.makedirs(os.path.join(main, 'var', 'oca_market'), exist_ok=True)
    for f in ('regime.json', 'regime_history.jsonl'):
        p = os.path.join(src, 'var', 'oca_market', f)
        if os.path.exists(p):
            shutil.copy(p, os.path.join(main, 'var', 'oca_market', f))


cases = [('synthetic', synthetic), ('empty', empty)]
if a.data and os.path.isdir(os.path.join(a.data, 'cores')):
    cases.append(('production', production))
bad = 0
for name, make in cases:
    roots = {s: os.path.join(a.dir, name, s) for s in ('py', 'cpp')}
    for r in roots.values():
        shutil.rmtree(r, ignore_errors=True)
        make(r)
    env = {k: v for k, v in os.environ.items() if k not in ('OCA_DATA', 'OCA_CORE', 'OCA_CORE_MAIN_DATA')}
    py = subprocess.run([sys.executable, '-m', 'oca_cores.scoreboard', '--data', roots['py']], capture_output=True,
                        text=True, cwd=a.public, env=dict(env, PYTHONPATH=a.public))
    cc = subprocess.run([a.bin, 'scoreboard', '--data', roots['cpp']], capture_output=True, text=True, env=env)
    fa, fb = (os.path.join(roots[s], 'var', 'oca_scoreboard', 'scoreboard.json') for s in ('py', 'cpp'))
    kills = []
    for r in roots.values():
        k = {}
        for c in ('ai', 'ai2', 'dev'):
            p = os.path.join(r, 'cores', c, 'agent', 'KILL')
            k[c] = open(p).read() if os.path.exists(p) else None
        kills.append(k)
    same = (py.returncode == cc.returncode == 0 and py.stdout == cc.stdout and filecmp.cmp(fa, fb, shallow=False)
            and kills[0] == kills[1])
    if kills[0] != kills[1]:
        print('  kill files differ: %s / %s' % tuple(kills))
    if not same:
        bad += 1
        print('  %s differs\n    python: %s %s\n    c++:    %s %s' % (name, py.stdout.strip(), py.stderr[-300:],
                                                                    cc.stdout.strip(), cc.stderr[-300:]))
    print('%s: %s  %s' % (name, 'equal' if same else 'DIFFER', py.stdout.strip()[:150]))
    # scoreboard --books (11/30): the same run plus every book marked to market; books.json and both lines equal
    py = subprocess.run([sys.executable, '-m', 'oca_cores.scoreboard', '--data', roots['py'], '--books'], capture_output=True,
                        text=True, cwd=a.public, env=dict(env, PYTHONPATH=a.public))
    cc = subprocess.run([a.bin, 'scoreboard', '--data', roots['cpp'], '--books'], capture_output=True, text=True, env=env)
    fa, fb = (os.path.join(roots[s], 'var', 'oca_scoreboard', 'books.json') for s in ('py', 'cpp'))
    same = (py.returncode == cc.returncode == 0 and py.stdout == cc.stdout and filecmp.cmp(fa, fb, shallow=False))
    if not same:
        bad += 1
        print('  %s --books differs\n    python: %s %s\n    c++:    %s %s' % (name, py.stdout.strip(), py.stderr[-300:],
                                                                            cc.stdout.strip(), cc.stderr[-300:]))
    print('%s --books: %s  %s' % (name, 'equal' if same else 'DIFFER', py.stdout.strip().splitlines()[-1][:150] if py.stdout.strip() else ''))
print('scoreboard parity: %d case(s) differ' % bad)
sys.exit(1 if bad else 0)
