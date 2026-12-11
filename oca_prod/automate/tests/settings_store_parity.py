#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
settings_store_parity.py: the C++ settings window's store (cpp/ocamon/settings_store.h, through
cpp/bin/settings_store_test) against oca_public's oca_trader/settings_store.py and oca_common/settings_files.py on
the same settings: the checks (the same problems, word for word), saves (the written file, the change record, the
backup) and restores, on twin data roots (OUT/py, OUT/cpp). Also checks that the catalog the C++ window embeds is
oca_public's current one (cpp/ocamon/make_catalog_header.py --check).

  settings_store_parity.py --public <oca_public python/ folder> --dir OUT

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
here = os.path.dirname(os.path.abspath(__file__))
ap.add_argument('--bin', default=os.path.join(here, '../../cpp/bin/settings_store_test'))
a = ap.parse_args()
for k in ('OCAvar', 'OCAetc', 'OCAdb', 'OCAtrading', 'OCA_CORE', 'OCA_DATA', 'OCAdata'):
    os.environ.pop(k, None)
sys.path.insert(0, a.public)
from oca_common import settings_files as SF  # noqa: E402
from oca_trader import settings_store as TS  # noqa: E402

SPECS = {s.file: s for s in SF.files(True, ('virtual', 'live_preview'))}
bad = 0


def py_store(root, f):
    if f == 'trade_settings.json':
        return TS.Store(os.path.join(root, 'trading', 'trade_settings.json'), os.path.join(root, 'db', 'settings'))
    return SF.FileStore(SPECS[f], os.path.join(root, 'etc'), os.path.join(root, 'db', 'settings'))


def py_check(root, f, doc, confirm=False):
    st = py_store(root, f)
    return st.check(doc, confirm) if f == 'trade_settings.json' else st.check(doc)


def cpp(*args):
    r = subprocess.run([a.bin] + [str(x) for x in args], capture_output=True, text=True)
    return json.loads(r.stdout) if r.stdout.strip() else {'error': 'no output: ' + r.stderr.strip()}


CHECKS = [
    ('trade_settings.json', {}), ('trade_settings.json', {'max_open_positions': 0}),
    ('trade_settings.json', {'entry_start': '23:00'}), ('trade_settings.json', {'entry_end': '9:00'}),
    ('trade_settings.json', {'max_risk_per_trade': 5000}), ('trade_settings.json', {'downtrend_gate': 'block'}),
    ('trade_settings.json', {'live_max_order_dollars': 200, 'live_max_daily_loss': 40}),
    ('trade_settings.json', {'bogus_key': 1}), ('trade_settings.json', {'api_key': 'x'}),
    ('trade_settings.json', {'downtrend_gate': 'maybe'}), ('trade_settings.json', {'virtual_cash': -5}),
    ('oca_cip.json', {}), ('oca_cip.json', {'min_score': 60, 'quotes': ['USD', 'USDC']}),
    ('oca_cip.json', {'candidates': 30.5}), ('oca_cip.json', {'zz': 1, 'aa': 2}), ('oca_cip.json', {'book': 'yes'}),
    ('oca_cip.json', {'quotes': []}), ('oca_cip.json', {'source': 'kraken'}), ('oca_cip.json', {'flatten_time': '24:10'}),
    ('oca_cip.json', {'candidates': 0}), ('oca_cip.json', {'daytrade_top': 0}), ('oca_cip.json', {'min_price': -1}),
    ('oca_cip.json', {'always': ['BTC-USD', 1]}), ('oca_cip.json', [1]),
    ('oca_tam.json', {'top': 12, 'max_stop_pct': 0.3}), ('oca_tam.json', {'top': True}), ('oca_tam.json', {'pool': 0}),
    ('oca_fam.json', {'min_market_cap': 5e8}), ('oca_fam.json', {'pullback_days': 3}),
    ('oca_cip_manager.json', {'cadence_min': 10}), ('oca_cip_manager.json', {'cadence_min': 0}),
    ('oca_cip_manager.json', {'cadence_min': -1}), ('oca_cip_manager.json', {'shorts_enabled': 1}),
    ('oca_cip_manager.json', {'daily': [{'at': '01:00', 'jobs': ['nope']}]}),
    ('oca_cip_manager.json', {'daily': [{'at': '1:00', 'jobs': ['validate']}]}),
    ('oca_cip_manager.json', {'daily': [{'at': '01:00', 'jobs': ['validate'], 'days': [9]}]}),
    ('oca_cip_manager.json', {'daily': [{'at': '01:00', 'jobs': []}]}), ('oca_cip_manager.json', {'daily': 5}),
    ('oca_cip_manager.json', {'whatever': 1}),
    ('oca_hold_manager/tam.json', {'every_min': 30}), ('oca_hold_manager/fam.json', {'every_min': 0}),
    ('oca_news_manager.json', {'tasks': [{'every_min': 10, 'offset_min': 2, 'jobs': ['news']}]}),
    ('oca_news_manager.json', {'tasks': [{'every_min': 0, 'jobs': ['news']}]}),
    ('oca_news_manager.json', {'tasks': [{'every_min': 5, 'jobs': ['zzz']}]}),
    ('oca_trader_manager.json', {'cycle_sec': 30}), ('oca_trader_manager.json', {'mode': 'live'}),
    ('oca_trader_manager.json', {'mode': 'live_preview'}), ('oca_trader_manager.json', {'flatten_at': '25:00'}),
    ('oca_trader_manager/coinbase/live_preview.json', {'cycle_sec': 45}),
    ('oca_trader_manager/coinbase/live_preview.json', {'mode': 'virtual'}),
]

shutil.rmtree(a.dir, ignore_errors=True)
py_root, cpp_root = os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp')
for r in (py_root, cpp_root):
    os.makedirs(r)
for f, doc in CHECKS:
    for confirm in ((False, True) if doc == {'downtrend_gate': 'block'} else (False,)):
        p = py_check(py_root, f, doc, confirm) if isinstance(doc, dict) else ['the file must hold a JSON object']
        c = cpp('check', cpp_root, f, json.dumps(doc), *(['--confirm-block'] if confirm else []))
        if p != c:
            bad += 1
            print('check %s %s%s: DIFFER\n  c++    %s\n  python %s' % (f, json.dumps(doc), ' (confirmed)' if confirm else '', c, p))

# saves, in order, on both roots: file content, record, backups; then a restore of the first record
SAVES = [('trade_settings.json', {'max_daily_loss': 400.0, 'symbol_denylist': ['DOGE-USD']}, 'tighter'),
         ('trade_settings.json', {'max_daily_loss': 400.0, 'symbol_denylist': ['DOGE-USD'], 'live_max_order_dollars': 250.0}, 'live cap'),
         ('oca_cip.json', {'min_score': 55.0, 'quotes': ['USD', 'USDC']}, 'usdc too'),
         ('oca_cip_manager.json', {'cadence_min': 10}, 'faster'),
         ('oca_hold_manager/tam.json', {'every_min': 30}, 'tam faster'),
         ('oca_trader_manager/coinbase/live_preview.json', {'cycle_sec': 45}, 'slower preview'),
         ('oca_tam.json', {'top': 10}, 'nothing changed')]


def strip(rec):
    return {k: v for k, v in rec.items() if k not in ('time', 'actor')} if isinstance(rec, dict) else rec


for f, values, note in SAVES:
    st = py_store(py_root, f)
    try:
        pr = strip(st.save(values, st.read(), note, actor='test'))
    except (TS.SaveError, SF.SaveError) as error:
        pr = {'error': str(error)}
    cr = strip(cpp('save', cpp_root, f, json.dumps(values), note))
    if pr != cr:
        bad += 1
        print('save %s: DIFFER\n  c++    %s\n  python %s' % (f, cr, pr))
    path = 'trading/trade_settings.json' if f == 'trade_settings.json' else 'etc/' + f
    pj = json.load(open(os.path.join(py_root, path))) if os.path.exists(os.path.join(py_root, path)) else None
    cj = json.load(open(os.path.join(cpp_root, path))) if os.path.exists(os.path.join(cpp_root, path)) else None
    if pj != cj or list(pj or {}) != list(cj or {}):
        bad += 1
        print('save %s: the files differ\n  c++    %s\n  python %s' % (f, cj, pj))
# restore the first record on both sides
TS.Store(os.path.join(py_root, 'trading', 'trade_settings.json'), os.path.join(py_root, 'db', 'settings')).restore(
    SF.history(os.path.join(py_root, 'db', 'settings'))[1], 'undo the cap', actor='test')
cr = cpp('restore', cpp_root, 1, 'undo the cap')
for side in (py_root, cpp_root):
    pass
pj = json.load(open(os.path.join(py_root, 'trading', 'trade_settings.json')))
cj = json.load(open(os.path.join(cpp_root, 'trading', 'trade_settings.json')))
if pj != cj:
    bad += 1
    print('restore: the files differ\n  c++    %s\n  python %s' % (cj, pj))
ph = [strip(r) for r in SF.history(os.path.join(py_root, 'db', 'settings'))]
ch = [strip(r) for r in SF.history(os.path.join(cpp_root, 'db', 'settings'))]
if ph != ch:
    bad += 1
    print('history: DIFFER (%d python records, %d c++)' % (len(ph), len(ch)))
pb = sorted(x.split('.')[0] for x in os.listdir(os.path.join(py_root, 'db', 'settings', 'backups')))
cb = sorted(x.split('.')[0] for x in os.listdir(os.path.join(cpp_root, 'db', 'settings', 'backups')))
if pb != cb:
    bad += 1
    print('backups: DIFFER c++ %s python %s' % (cb, pb))
gen = os.path.join(here, '../../cpp/ocamon/make_catalog_header.py')
r = subprocess.run([sys.executable, gen, '--public', a.public, '--check'], capture_output=True, text=True)
if r.returncode:
    bad += 1
    print(r.stdout.strip())
print('settings store parity: %d checks, %d saves + restore, %d differ' % (len(CHECKS) + 1, len(SAVES), bad))
sys.exit(1 if bad else 0)
