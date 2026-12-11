#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
cores_parity.py: oca_prod's C++ core registry (cpp/bin/oca_cores) against oca_public's oca_cores.registry on twin
scratch roots: the same commands, the same output, the same registry.json and core.json bytes, the same refusals.
oca_public's REPO_ROLE is set to 'production' here (oca_prod is the production checkout), so paper / live on the
production core are allowed on both sides.

  cores_parity.py --public <oca_public python/ folder> --dir SCRATCH

Writes only under SCRATCH. Exit 0 = equal.
"""

import argparse
import contextlib
import datetime
import filecmp
import io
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
sys.path.insert(0, a.public)
from oca_cores import registry as R  # noqa: E402

R.REPO_ROLE = 'production'
UTC = datetime.timezone.utc
NOW = datetime.datetime(2026, 11, 18, 12, 0, tzinfo=UTC)
py_root, c_root = os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp')
for r in (py_root, c_root):
    shutil.rmtree(r, ignore_errors=True)
    os.makedirs(r)


def py(args, extra_env=None):
    env = dict(os.environ, OCA_DATA=py_root)
    env.pop('OCA_CORE', None)
    env.pop('OCA_CORE_MAIN_DATA', None)
    env.update(extra_env or {})
    old = dict(os.environ)
    os.environ.clear()
    os.environ.update(env)
    out, err = io.StringIO(), io.StringIO()
    try:
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            if args[0] == 'init':   # the added stamp: a fixed time on both sides is not possible from the CLI
                try:
                    print(R.init(py_root, args[1], *(args[2:] + ['', '', R.PUBLIC][len(args[2:]):]), now=NOW))
                    code = 0
                except R.CoreError as e:
                    print('error: %s' % e, file=sys.stderr)
                    code = 1
            else:
                code = R.main(args)
    finally:
        os.environ.clear()
        os.environ.update(old)
    return code, out.getvalue().replace(py_root, 'ROOT'), err.getvalue().replace(py_root, 'ROOT')


def cpp(args, extra_env=None):
    env = dict(os.environ, OCA_DATA=c_root)
    env.pop('OCA_CORE', None)
    env.pop('OCA_CORE_MAIN_DATA', None)
    env.update(extra_env or {})
    if args[0] == 'init':
        args = ['init', args[1]] + sum([[f, v] for f, v in zip(('--owner', '--node', '--base'), args[2:])], [])
    got = subprocess.run([a.bin] + args, capture_output=True, text=True, env=env)
    return got.returncode, got.stdout.replace(c_root, 'ROOT'), got.stderr.replace(c_root, 'ROOT')


def fix_added(root):   # the C++ init stamps the wall clock: set it to NOW for the byte compare
    p = os.path.join(root, 'cores', 'registry.json')
    if os.path.exists(p):
        d = json.load(open(p))
        for c in d['cores'].values():
            if 'added' in c:
                c['added'] = NOW.strftime('%Y-%m-%dT%H:%M:%SZ')
        open(p, 'w').write(json.dumps(d, indent=2, sort_keys=True) + '\n')


def write_both(rel, text):
    for r in (py_root, c_root):
        p = os.path.join(r, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        open(p, 'w').write(text)


bad = 0
steps = [
    (['list'], None),
    (['show'], None),
    (['env'], None),
    (['show', 'nope'], None),
    (['init', 'dev1', 'personal', 'primary-host'], None),
    (['init', 'dev1'], None),
    (['init', 'Bad'], None),
    (['init', 'all'], None),
    (['init', 'dev2', '', '', 'nope'], None),
    (['init', 'dev2', 'opencrypto', '', 'dev1'], None),
    (['list'], None),
    (['show', 'dev1'], None),
    (['env', 'dev1'], None),
    (['env'], {'OCA_CORE': 'dev2'}),
    (['show'], {'OCA_CORE': 'dev1'}),
    ('manifest', 'cores/dev1/core.json', {'run_mode': 'paper'}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'run_mode': 'live', 'name': 'dev1'}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'models': ['cip', 'xam']}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'stages': {'tam': {'plans': {}, 'bogus': 1, 'alpha': 2}}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'api': 'kraken'}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'enabled': True, 'own_trades': True, 'backend': 'claude_code', 'auth': 'cli', 'model': 'claude-sonnet-5-5', 'windows': [['09:00', '11:00']], 'every_min': 20, 'max_cost_usd_per_day': 2, 'kill_if_net_negative_days': 5, 'price_usd_per_mtok': {'in': 3, 'out': 15.0}}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'backend': 'command', 'command': ['x', '{prompt}'], 'reply': 'stdout', 'key_env': 'K', 'key_file': '~/k', 'timeout_sec': 30}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'enabled': 1}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'live_ok': 'yes'}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'backend': 'gpt'}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'auth': 'oauth'}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'reply': 'json'}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'model': 5}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'timeout_sec': 29}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'timeout_sec': True}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'every_min': 0}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'every_min': 1441}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'kill_if_net_negative_days': None}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'kill_if_net_negative_days': 366}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'max_cost_usd_per_day': 0}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'max_cost_usd_per_day': True}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'max_cost_usd_per_day': None}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'price_usd_per_mtok': {'in': 1}}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'price_usd_per_mtok': {'in': 1, 'out': -1}}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'price_usd_per_mtok': {'in': 1, 'out': 2, 'x': 3}}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'price_usd_per_mtok': None}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'windows': ['09:00-10:00']}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'windows': [['24:00', '25:00']]}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'windows': [['09:00']]}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'windows': []}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'command': 'claude -p'}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'command': ['a', 1]}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'bogus': 1}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': 'notadict'}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'enabled': True}, 'run_mode': 'paper'}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'agent': {'enabled': True, 'live_ok': True}, 'run_mode': 'paper'}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'extra': 1, 'another': 2}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/dev1/core.json', {'market': 'futures', 'models': ['cip', 'tam'], 'cip_settings': ['--candidates', '30'],
                                          'lists': {'daytrade_top': 5}, 'stages': {'cip': {'cip_score': {'w': 1.5}}}}),
    (['show', 'dev1'], None),
    ('manifest', 'cores/public/core.json', {'run_mode': 'paper', 'api': 'coinbase', 'web': {'upload': True}}),
    (['show'], None),
    (['show', 'public'], None),
    (['promote', 'dev1', '--force'], None),
    (['list'], None),
    (['env', 'public'], None),
    (['show', 'public'], None),
    (['show', 'dev1'], None),
    (['env', 'dev1'], None),
    (['promote', 'public', '--force'], None),
    (['list'], None),
]
for i, st in enumerate(steps):
    if st[0] == 'manifest':
        write_both(st[1], json.dumps(st[2]))
        continue
    args, env = st
    p, c = py(args, env), cpp(args, env)
    fix_added(c_root)
    same = p == c
    if not same:
        bad += 1
        print('step %d %s %s differs:\n  python: %r\n  c++:    %r' % (i, ' '.join(args), env or '', p, c))
    for base, _, files in os.walk(py_root):
        for f in files:
            rel = os.path.relpath(os.path.join(base, f), py_root)
            q = os.path.join(c_root, rel)
            if not os.path.exists(q) or not filecmp.cmp(os.path.join(base, f), q, shallow=False):
                bad += 1
                print('step %d: %s differs or is missing' % (i, rel))

# promotion window and open positions (library calls on the Python side, the CLI cannot fix the time)
os.environ['OCA_DATA'] = c_root
for root in (py_root, c_root):
    d = os.path.join(root, 'trading', 'coinbase', 'paper')
    os.makedirs(d, exist_ok=True)
    open(os.path.join(d, '2026-11-18.jsonl'), 'w').write(
        '{"product_id": "BTC-USD", "open": true}\n{"product_id": "ETH-USD", "working": true}\n'
        '{"product_id": "ETH-USD", "working": false}\nnot json\n{"open": true}\n')
for when in ('2026-11-18T23:00:00-05:00', '2026-11-18T23:56:00-05:00', '2026-11-19T00:30:00-05:00', '2026-11-19T01:00:00-05:00'):
    t = datetime.datetime.fromisoformat(when)
    try:
        R.set_production(py_root, 'dev2', t)
        pr = 'promoted'
    except R.CoreError as e:
        pr = 'error: %s' % e
    got = subprocess.run([a.bin, 'promote', 'dev2', '--now', str(int(t.timestamp()))], capture_output=True, text=True,
                         env=dict(os.environ, OCA_DATA=c_root))
    cr = (got.stderr.strip() or 'promoted') if got.returncode else 'promoted'
    print('promote dev2 at %s: python %s | c++ %s' % (when, pr, cr))
    if pr != cr:
        bad += 1
    if pr == 'promoted':
        break
for mode, core, want in (('paper', '', 0), ('live', '', 0), ('virtual', 'dev1', 0), ('paper', 'dev1', 1), ('live', 'dev2', 1), ('paper', 'nope', 1)):
    args = ['check-mode', mode] + ([core] if core else [])
    got = subprocess.run([a.bin] + args, capture_output=True, text=True, env=dict(os.environ, OCA_DATA=c_root))
    ok = got.returncode == want
    bad += 0 if ok else 1
    print('check-mode %s %s: exit %d (want %d) %s' % (mode, core or '(production)', got.returncode, want,
                                                     (got.stdout + got.stderr).strip()))
print('cores parity: %d differences' % bad)
sys.exit(1 if bad else 0)
