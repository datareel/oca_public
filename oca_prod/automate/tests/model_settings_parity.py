#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
model_settings_parity.py: oca_prod's live model settings files (cpp/oca_common/model_settings.h, through
cpp/bin/model_settings_test and cpp/bin/oca_ops check) against oca_public's oca_common/model_settings.load and
oca_ops/check.py on the same files: etc/oca_cip.json, oca_tam.json, oca_fam.json, good and bad.

  model_settings_parity.py --public <oca_public python/ folder> --dir OUT

Each case writes one file in its own roots (OUT/<case>/py, OUT/<case>/cpp) and compares: the settings the run gets,
the problem text, var/oca_settings_problems.json (the time field left out) and the process check's settings lines.
A file that is not valid JSON is compared on "refused" only (the JSON parsers word their errors differently).
Writes only under OUT. Exit 0 = equal.
"""

import argparse
import dataclasses
import json
import os
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
here = os.path.dirname(os.path.abspath(__file__))
ap.add_argument('--bin', default=os.path.join(here, '../../cpp/bin'))
a = ap.parse_args()
for k in ('OCAvar', 'OCAetc', 'OCAproc', 'OCAlogs', 'OCAtrading', 'OCA_CORE', 'OCA_CORE_MAIN_DATA', 'OCA_DATA', 'OCAdata'):
    os.environ.pop(k, None)
sys.path.insert(0, a.public)
from oca_common import model_settings as MS  # noqa: E402
from oca_cip.config import Settings as CipSettings  # noqa: E402
from oca_tam.model import TamSettings  # noqa: E402
from oca_fam.model import FamSettings  # noqa: E402
from oca_ops import check as ops_check  # noqa: E402

CLS = {'oca_cip': (CipSettings, MS.CIP_KEYS), 'oca_tam': (TamSettings, None), 'oca_fam': (FamSettings, None)}
BAD_JSON = object()

CASES = [   # (case, file name, file content (None = no file), extra C++ flags, Python cli)
    ('cip_none', 'oca_cip', None, [], {}),
    ('cip_empty', 'oca_cip', {}, [], {}),
    ('cip_some', 'oca_cip', {'min_score': 60, 'candidates': 25, 'quotes': ['USD', 'USDC'], 'book': False,
                             'flatten_time': '23:50', 'max_spread_pct': 0.25}, [], {}),
    ('cip_all', 'oca_cip', {'source': 'coinbase', 'quotes': ['USDC'], 'min_quote_volume': 2500000, 'min_price': 0.0001,
                            'include_stablecoins': True, 'candidates': 30, 'always': ['BTC-USD'], 'hourly_days': 20,
                            'min_bars': 150, 'fresh_bars': 4, 'breakout_hours': 72, 'min_score': 45.5,
                            'daytrade_top': 8, 'daytrade_min_score': 35, 'daytrade_lookback': 20,
                            'peak_threshold': 1.5, 'peak_soon_hours': 3, 'max_spread_pct': 0.3,
                            'min_depth_usd': 75000, 'book': True, 'gainers_top': 20, 'gainers_min_change': 0.03,
                            'flatten_time': '23:45', 'weekend_size': 0.25, 'keep_runs': 30}, [], {}),
    ('cip_flags', 'oca_cip', {'source': 'coingecko', 'book': True, 'min_score': 70},
     ['--source', 'coinbase', '--no-book'], {'source': 'coinbase', 'book': False}),
    ('cip_unknown', 'oca_cip', {'min_score': 60, 'zeta': 1, 'alpha': 2}, [], {}),
    ('cip_site_url', 'oca_cip', {'site_url': 'x'}, [], {}),
    ('cip_int_float', 'oca_cip', {'candidates': 30.0}, [], {}),
    ('cip_bool_int', 'oca_cip', {'candidates': True}, [], {}),
    ('cip_bool_float', 'oca_cip', {'min_score': False}, [], {}),
    ('cip_str_bool', 'oca_cip', {'book': 'yes'}, [], {}),
    ('cip_num_str', 'oca_cip', {'flatten_time': 2355}, [], {}),
    ('cip_list', 'oca_cip', {'quotes': 'USD'}, [], {}),
    ('cip_list_items', 'oca_cip', {'always': ['BTC-USD', 3]}, [], {}),
    ('cip_two_bad', 'oca_cip', {'min_score': 'x', 'candidates': 'y'}, [], {}),
    ('cip_not_object', 'oca_cip', [1, 2], [], {}),
    ('cip_bad_json', 'oca_cip', BAD_JSON, [], {}),
    ('cip_bad_json_flags', 'oca_cip', BAD_JSON, ['--no-book'], {'book': False}),
    ('tam_some', 'oca_tam', {'top': 15, 'min_score': 50, 'max_stop_pct': 0.3, 'pool': 120}, [], {}),
    ('tam_all', 'oca_tam', {'pool': 80, 'min_quote_volume': 3000000, 'history_days': 400, 'min_bars': 180, 'top': 12,
                            'min_score': 58.5, 'buy_days': 2, 'pullback_days': 5, 'max_hold_days': 120,
                            'max_stop_pct': 0.25, 'cooldown_days': 2, 'keep_runs': 40}, [], {}),
    ('tam_unknown', 'oca_tam', {'min_market_cap': 5}, [], {}),
    ('tam_bad', 'oca_tam', {'top': 10.5}, [], {}),
    ('fam_some', 'oca_fam', {'min_market_cap': 200000000, 'review_days': 60}, [], {}),
    ('fam_all', 'oca_fam', {'pool': 90, 'min_quote_volume': 300000, 'min_market_cap': 150000000, 'history_days': 1200,
                            'min_bars': 300, 'top': 8, 'min_score': 62, 'buy_days': 10, 'accumulate_days': 45,
                            'max_hold_days': 1000, 'review_days': 60, 'cooldown_days': 10, 'keep_runs': 50}, [], {}),
    ('fam_float_fields', 'oca_fam', {'min_market_cap': 5e8, 'min_quote_volume': 250000.5}, [], {}),
    ('cip_float_fields', 'oca_cip', {'min_quote_volume': 2500000.5, 'min_depth_usd': 75000}, [], {}),
    ('fam_bad', 'oca_fam', {'pullback_days': 3}, [], {}),
    ('fam_bad_json', 'oca_fam', BAD_JSON, [], {}),
]


def write_file(root, name, content):
    os.makedirs(os.path.join(root, 'etc'), exist_ok=True)
    if content is None:
        return
    with open(os.path.join(root, 'etc', name + '.json'), 'w') as f:
        f.write('{"min_score": 60,,}' if content is BAD_JSON else json.dumps(content, indent=1))


def problems(root):
    p = os.path.join(root, 'var', 'oca_settings_problems.json')
    if not os.path.exists(p):
        return None
    doc = json.load(open(p))
    return {k: {kk: vv for kk, vv in v.items() if kk != 'time'} for k, v in doc.items()}


def settings_lines(env_root, cpp):
    if cpp:
        env = dict(os.environ, OCA_DATA=env_root)
        subprocess.run([os.path.join(a.bin, 'oca_ops'), 'check', '--quiet'], env=env, capture_output=True, text=True)
        doc = json.load(open(os.path.join(env_root, 'proc', 'oca_process_check.json')))
    else:
        doc = ops_check.check(env={'OCA_DATA': env_root})
    return [(c['level'], c['text']) for c in doc['checks'] if c['area'] == 'settings']


bad = 0
shutil.rmtree(a.dir, ignore_errors=True)
for case, name, content, flags, cli in CASES:
    py_root, cpp_root = os.path.join(a.dir, case, 'py'), os.path.join(a.dir, case, 'cpp')
    for r in (py_root, cpp_root):
        write_file(r, name, content)
    cls, keys = CLS[name]
    st, py_problem = MS.load(py_root, name, cls, keys, cli)
    allowed = list(keys) if keys else [f.name for f in dataclasses.fields(cls)]
    py_settings = {k: (list(v) if isinstance(v, tuple) else v) for k, v in dataclasses.asdict(st).items() if k in allowed}
    r = subprocess.run([os.path.join(a.bin, 'model_settings_test'), cpp_root, name] + flags, capture_output=True, text=True)
    if r.returncode != 0:
        print('%s: model_settings_test exit %d: %s' % (case, r.returncode, r.stderr.strip()))
        bad += 1
        continue
    out = json.loads(r.stdout)
    diffs = []
    if out['settings'] != py_settings:
        diffs.append('settings: c++ %s python %s' % (
            {k: v for k, v in out['settings'].items() if py_settings.get(k) != v},
            {k: v for k, v in py_settings.items() if out['settings'].get(k) != v}))
    pp, cp = problems(py_root), problems(cpp_root)
    if content is BAD_JSON:
        if not (py_problem and out['problem']):
            diffs.append('bad JSON not refused on both sides: python %r c++ %r' % (py_problem, out['problem']))
        for d in (pp, cp):
            for v in (d or {}).values():
                v.pop('error', None)
        pl, cl = settings_lines(py_root, False), settings_lines(cpp_root, True)
        pl = [(lv, t.split(': ')[0]) for lv, t in pl]
        cl = [(lv, t.split(': ')[0]) for lv, t in cl]
    else:
        if out['problem'] != py_problem:
            diffs.append('problem: c++ %r python %r' % (out['problem'], py_problem))
        pl, cl = settings_lines(py_root, False), settings_lines(cpp_root, True)
    for d in (pp, cp):     # the path differs by root only
        for v in (d or {}).values():
            v['path'] = os.path.relpath(v['path'], os.path.dirname(os.path.dirname(v['path'])))
    if pp != cp:
        diffs.append('problems file: c++ %s python %s' % (cp, pp))
    if pl != cl:
        diffs.append('check lines: c++ %s python %s' % (cl, pl))
    if diffs:
        bad += 1
        print('%s: DIFFER\n  %s' % (case, '\n  '.join(diffs)))
# a good file after a bad one drops the entry (both sides), and an unreadable problems file
for side in ('py', 'cpp'):
    root = os.path.join(a.dir, 'recover', side)
    write_file(root, 'oca_tam', {'top': 'x'})
    write_file(root, 'oca_fam', {'top': 'y'})
recover = {}
for side in ('py', 'cpp'):
    root = os.path.join(a.dir, 'recover', side)
    for step in ('bad', 'good'):
        if step == 'good':
            write_file(root, 'oca_tam', {'top': 12})
        if side == 'py':
            MS.load(root, 'oca_tam', TamSettings)
            MS.load(root, 'oca_fam', FamSettings)
        else:
            for n in ('oca_tam', 'oca_fam'):
                subprocess.run([os.path.join(a.bin, 'model_settings_test'), root, n], capture_output=True)
        recover[(side, step)] = (sorted((problems(root) or {}).keys()), settings_lines(root, side == 'cpp'))
    with open(os.path.join(root, 'var', 'oca_settings_problems.json'), 'w') as f:
        f.write('{broken')
    recover[(side, 'unreadable')] = settings_lines(root, side == 'cpp')
for step in ('bad', 'good', 'unreadable'):
    if recover[('py', step)] != recover[('cpp', step)]:
        bad += 1
        print('recover %s: DIFFER c++ %s python %s' % (step, recover[('cpp', step)], recover[('py', step)]))
print('model settings parity: %d cases + recover, %d differ' % (len(CASES), bad))
sys.exit(1 if bad else 0)
