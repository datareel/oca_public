#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
monitor_parity.py: every OCA C++ view window's --dump against its oca_public Tk twin's (python/oca_monitor), on
oca_public's test data root (made in a scratch folder) and, with --live ROOT, on a real data root (read only; the
clock and the "Ns ago" ages are masked, since the two run a moment apart).

    automate/tests/monitor_parity.py --public <oca_public>/python [--live ROOT]

Pairs: oca_cockpit, oca_trader_flow, oca_trades, oca_models, oca_journal_app, oca_picks_app, oca_learn (with a few
modes, cores and days each). Exit 0 when every dump is equal.
"""

import argparse
import os
import re
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BIN = os.path.join(HERE, '..', '..', 'cpp', 'bin')
PAIRS = [('oca_cockpit', 'cockpit_app', [[]]),
         ('oca_trader_flow', 'trader_flow_app', [[], ['--mode', 'virtual_futures'], ['--at', '09:30']]),
         ('oca_trades', 'trades_app', [[], ['--mode', 'virtual_futures'], ['--core', 'dev']]),
         ('oca_models', 'models_app', [[], ['--tab', 'News'], ['--core', 'dev']]),
         ('oca_journal_app', 'journal_app', [[], ['--mode', 'virtual_futures'], ['--days', '30'], ['--core', 'dev']]),
         ('oca_picks_app', 'picks_app', [[], ['--core', 'dev']]),
         ('oca_learn', 'learn_app', [[], ['--days', '30'], ['--core', 'dev']])]
MASK = [(re.compile(r'\d+[smhd] ago'), 'N ago'), (re.compile(r'\d\d:\d\d:\d\d ET'), 'T ET')]


def masked(text):
    for r, s in MASK:
        text = r.sub(s, text)
    return text


def run(cmd, cwd=None, env=None):
    return subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, text=True).stdout


def compare(public, root, mask):
    bad = 0
    env = dict(os.environ, PYTHONPATH=public)
    for prog, mod, variants in PAIRS:
        for v in variants:
            a = run([os.path.join(BIN, prog), '--data', root, '--dump'] + v)
            b = run([sys.executable, '-m', 'oca_monitor.' + mod, '--data', root, '--dump'] + v, cwd=public, env=env)
            if mask:
                a, b = masked(a), masked(b)
            ok = a == b and a.strip() != ''
            bad += not ok
            print('%s  %s %s (%d lines)' % ('PASS' if ok else 'FAIL', prog, ' '.join(v), a.count('\n')))
            if not ok:
                for la, lb in zip(a.split('\n'), b.split('\n')):
                    if la != lb:
                        print('    C++:    ' + la[:200] + '\n    Python: ' + lb[:200])
                        break
    return bad


def main():
    p = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    p.add_argument('--public', required=True, help="oca_public's python folder")
    p.add_argument('--live', help='also compare on this data root (read only)')
    a = p.parse_args()
    public = os.path.abspath(a.public)
    with tempfile.TemporaryDirectory() as tmp:
        make = 'from oca_monitor.tests.test_monitor import make_root; print(make_root(%r)[0])' % tmp
        root = run([sys.executable, '-c', make], cwd=public, env=dict(os.environ, PYTHONPATH=public)).strip()
        print('== the test data root')
        bad = compare(public, root, False)
    if a.live:
        print('== ' + a.live + ' (read only)')
        bad += compare(public, a.live, True)
    print('ALL PASS' if not bad else '%d FAILED' % bad)
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
