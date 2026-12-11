#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
managers_parity.py: oca_prod's C++ process managers (cpp/bin/oca_*_manager plan) against oca_public's
python/oca_managers/manager.py on the same fake clock: every child job each starts, and when, over a stretch of days
(the 15 minute CIP chains and daily jobs, the trader's cycles and flatten, TAM / FAM, the news manager's tasks), across
the DST changes. Children take --run-sec seconds and exit 0; a plan is made for every day.

  managers_parity.py --public <oca_public python/ folder> --dir SCRATCH [--run-sec 40]

Writes only under SCRATCH. Exit 0 = equal.
"""

import argparse
import datetime
import json
import os
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--run-sec', type=float, default=40)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin'))
a = ap.parse_args()
sys.path.insert(0, a.public)
shutil.rmtree(a.dir, ignore_errors=True)
os.makedirs(a.dir)
os.environ.update(OCA_DATA=a.dir, OCAdata=a.dir, OCA_PUBLIC_FRAGMENTS='off')
for k in ('OCAvar', 'OCAetc', 'OCAlogs', 'OCA_CORE'):
    os.environ.pop(k, None)
from oca_common import clock  # noqa: E402
from oca_managers import manager as M  # noqa: E402

ET = clock.ET


class Fake:
    def __init__(self, t):
        self.t = t


class Proc:
    def __init__(self, fake, end):
        self.fake, self.end, self.pid = fake, end, 4242

    def poll(self):
        return 0 if self.fake.t >= self.end else None

    def wait(self):
        return 0


def python_plan(base, start, hours, model=None, extra=None):
    fake = Fake(start)
    started = []
    name = M.name_of(base, model)

    def runner(job):
        started.append((fake.t, job))
        return Proc(fake, fake.t + a.run_sec)
    real_time = M.time.time
    M.time.time = lambda: fake.t
    try:
        mgr = M.Manager(name, '', runner=runner, now=lambda: datetime.datetime.fromtimestamp(fake.t, ET),
                        plan_day=lambda: datetime.datetime.fromtimestamp(fake.t, ET).date().isoformat())
        end = start + hours * 3600
        while fake.t < end:
            mgr.step()
            fake.t += 1.0
    finally:
        M.time.time = real_time
    return ['%s %s' % (datetime.datetime.fromtimestamp(t, ET).strftime('%Y-%m-%d %H:%M:%S'), j) for t, j in started]


def cpp_plan(base, start, hours, model=None):
    args = [os.path.join(a.bin, base)] + (['--model', model] if model else []) + \
        ['plan', '--from', str(int(start)), '--hours', str(hours), '--run-sec', str(a.run_sec)]
    got = subprocess.run(args, capture_output=True, text=True, env=dict(os.environ))
    if got.returncode:
        print(got.stderr)
    return [x for x in got.stdout.splitlines() if 'WARNING' not in x and 'ERROR' not in x]


bad = 0
cases = [('oca_cip_manager', None, '2026-10-31 22:00', 30),     # the fall-back night (11/01 01:00-02:00 twice)
         ('oca_cip_manager', None, '2027-03-13 22:00', 26),     # spring forward (03/14 02:00-03:00 missing)
         ('oca_trader_manager', None, '2026-11-18 23:40', 1.0),
         ('oca_trader_manager', None, '2026-10-31 23:30', 3.0),
         ('oca_hold_manager', 'tam', '2026-10-31 20:00', 30),
         ('oca_hold_manager', 'fam', '2027-03-13 12:00', 30),
         ('oca_news_manager', None, '2026-11-18 10:00', 3),
         ('oca_cip_manager', None, '2026-11-18 10:00', 3, {'shorts_enabled': True}),      # + shorts_scan in the chain
         ('oca_trader_manager', None, '2026-11-18 10:00', 0.5, {'shorts_enabled': True})]  # + shorts_cycle
for case in cases:
    base, model, when, hours = case[:4]
    over = case[4] if len(case) > 4 else {}
    start = datetime.datetime.strptime(when, '%Y-%m-%d %H:%M').replace(tzinfo=ET).timestamp()
    for sub in ('var', 'etc', 'logs'):
        shutil.rmtree(os.path.join(a.dir, sub), ignore_errors=True)
    # the same config on both sides: oca_public's defaults (production adds market_import to the CIP days; its news
    # task waits for the C++ news port)
    os.makedirs(os.path.join(a.dir, 'etc'), exist_ok=True)
    if base in ('oca_cip_manager', 'oca_news_manager') or over:
        json.dump({**M.DEFAULTS[base], **over}, open(os.path.join(a.dir, 'etc', base + '.json'), 'w'))
    py = python_plan(base, start, hours, model)
    c = cpp_plan(base, start, hours, model)
    what = '%s%s from %s for %s h%s' % (base, ' ' + model if model else '', when, hours, ' ' + json.dumps(over) if over else '')
    if py == c:
        print('%s: equal (%d starts)' % (what, len(py)))
        continue
    bad += 1
    import difflib
    d = [x for x in difflib.unified_diff(py, c, 'python', 'c++', n=1, lineterm='')]
    print('%s differs (%d python, %d c++ starts):\n  %s' % (what, len(py), len(c), '\n  '.join(d[:16])))
print('managers parity: %d differ' % bad)
sys.exit(1 if bad else 0)
