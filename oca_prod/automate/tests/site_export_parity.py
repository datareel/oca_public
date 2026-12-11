#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
site_export_parity.py: cpp/bin/oca_cores site (the ocacore.com export, ocacore-site/1) against oca_public's
oca_cores.site_export on the same main roots: oca_public's test fixture (python/oca_cores/tests/test_site_export.py
make_fixture: the production CIP book with an open position, an AI CIP core with a long non-ASCII reason, a killed
core, a FAM hold book with a closed and an open plan, the owner's core that must never show), the same root with an
etc/ocacore_site.json list, and with --data a read-only use of a real main root. Both write their file under OUT; the
files and the summary lines must be equal.

  site_export_parity.py --public <oca_public python/ folder> --dir OUT [--data OCA_DATA]

Writes only under OUT. Exit 0 = equal.
"""

import argparse
import json
import os
import shutil
import subprocess
import sys
import time

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--data', default='')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_cores'))
a = ap.parse_args()
public = os.path.abspath(a.public)
sys.path.insert(0, public)
from oca_cores.tests.test_site_export import NOW, make_fixture  # noqa: E402

out = os.path.abspath(a.dir)
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out)
env = dict(os.environ)
for k in ('OCA_CORE_MAIN_DATA', 'OCAdata', 'OCA_PROD_DATA', 'OCA_CORE'):
    env.pop(k, None)
env['OCA_PRIVATE_CORES'] = 'personal'   # the Python side's private core list (its default is the public copy's name)


def run(main, now, tag):
    env['OCA_DATA'] = main
    pf, cf = os.path.join(out, tag + '.python.json'), os.path.join(out, tag + '.cpp.json')
    p = subprocess.run([sys.executable, '-m', 'oca_cores.site_export', '--data', main, '--out', pf, '--now', str(now)],
                       cwd=public, env=env, capture_output=True, text=True)
    c = subprocess.run([a.bin, 'site', '--data', main, '--out', cf, '--now', str(now)], env=env, capture_output=True, text=True)
    if p.returncode or c.returncode:
        print('%s: python rc %d (%s), c++ rc %d (%s)' % (tag, p.returncode, p.stderr.strip()[-300:], c.returncode, c.stderr.strip()[-300:]))
        return 1
    pl, cl = p.stdout.replace('python.json', 'X'), c.stdout.replace('cpp.json', 'X')
    same = open(pf, 'rb').read() == open(cf, 'rb').read() and pl == cl
    n = len(json.load(open(pf))['cores'])
    print('%s: %s (%d cores)' % (tag, 'equal' if same else 'DIFFER', n))
    if not same:
        os.system('diff %s %s | head -40' % (pf, cf))
        if pl != cl:
            print('  python: %s  c++:    %s' % (pl, cl))
    return 0 if same else 1


bad = 0
fx = make_fixture(os.path.join(out, 'fixture'))
bad += run(fx, NOW, 'fixture')
bad += run(fx, NOW + 3 * 3600, 'fixture_later')
os.makedirs(os.path.join(fx, 'etc'), exist_ok=True)
with open(os.path.join(fx, 'etc', 'ocacore_site.json'), 'w') as f:
    json.dump({'cores': [{'key': 'mine', 'core': 'personal', 'book': 'cip', 'label': 'personal'},
                         {'key': 'fam', 'core': 'claude_code_ai_trader', 'book': 'virtual_fam', 'label': 'FAM', 'kind': 'ai'},
                         {'key': 'prod', 'core': '@production', 'book': 'cip', 'label': 'Production', 'model': 7}]}, f)
bad += run(fx, NOW, 'fixture_config')
if a.data:
    bad += run(os.path.abspath(a.data), int(time.time()), 'data')
print('site export parity: %d differ' % bad)
sys.exit(1 if bad else 0)
