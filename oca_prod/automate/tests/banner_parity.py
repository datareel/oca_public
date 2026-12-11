#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
banner_parity.py: cpp/bin/oca_banner against open_crypto's oca_banner.py (the site banner tool oca_prod takes over):
the same commands in order on two files, at fixed times; the files and the printed lines equal, the exit codes equal.

  banner_parity.py --banner-py <open_crypto>/python/oca_cip/oca_banner.py --dir OUT
"""

import argparse
import contextlib
import datetime
import importlib.util
import io
import os
import shutil
import subprocess
import sys
from zoneinfo import ZoneInfo

ap = argparse.ArgumentParser()
ap.add_argument('--banner-py', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_banner'))
a = ap.parse_args()
spec = importlib.util.spec_from_file_location('oca_banner_py', a.banner_py)
B = importlib.util.module_from_spec(spec)
spec.loader.exec_module(B)
ET = ZoneInfo('America/New_York')
shutil.rmtree(a.dir, ignore_errors=True)
os.makedirs(a.dir)
PF, CF = os.path.join(a.dir, 'py', 'oca_banner.json'), os.path.join(a.dir, 'cpp', 'oca_banner.json')
t0 = datetime.datetime(2026, 11, 19, 12, 34, 56, tzinfo=ET)
steps = [
    (0, ['list']),
    (0, ['maintenance', '2026-11-21 02:00', '2026-11-21 04:00', 'Patching:  data   updates pause', '--link', '/crypto/cip/']),
    (60, ['maintenance', '2026-11-21 02:00', '2026-11-21 03:00', 'Second window — same start']),
    (120, ['news', 'Validation pages are live', '--until', '2026-11-22 00:00']),
    (130, ['news', 'Forever news', '--from', '2026-11-19 13:00', '--link', 'https://ocacore.com/x']),
    (140, ['maintenance', 'now', '2026-11-19 13:30', 'Now window', '--notice-hours', '1.5']),
    (150, ['list']),
    (160, ['remove', 'm-20261121-0200-2']),
    (170, ['remove', 'nope']),
    (180, ['news', '   ']),
    (190, ['news', 'x' * 301]),
    (200, ['news', 'bad link', '--link', 'http://x']),
    (210, ['maintenance', '2026-11-19 10:00', '2026-11-19 11:00', 'past']),
    (220, ['maintenance', 'tomorrow', '2026-11-19 11:00', 'bad time']),
    (3600 * 2, ['list']),                     # the 13:30 window expired: dropped on the next change
    (3600 * 2 + 5, ['news', 'after']),
    (3600 * 50, ['list']),
    (3600 * 50 + 5, ['clear']),
    (3600 * 50 + 9, ['list']),
]
bad = 0
for off, args in steps:
    now = t0 + datetime.timedelta(seconds=off)
    out, err = io.StringIO(), io.StringIO()
    with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
        rc_py = B.main(['--file', PF] + args, now=now)
    got = subprocess.run([a.bin, '--file', CF, '--now', str(int(now.timestamp()))] + args, capture_output=True, text=True)
    py_out = out.getvalue().replace(PF, 'FILE')
    c_out = got.stdout.replace(CF, 'FILE')
    files_py = open(PF).read() if os.path.exists(PF) else '<none>'
    files_c = open(CF).read() if os.path.exists(CF) else '<none>'
    ok = rc_py == got.returncode and py_out == c_out and files_py == files_c
    print('%-4s +%-7d %s' % ('ok' if ok else 'DIFF', off, ' '.join(args)[:70]))
    if not ok:
        bad += 1
        print('   rc python %s c++ %s\n   python out: %r\n   c++ out:    %r' % (rc_py, got.returncode, py_out[:300], c_out[:300]))
        if files_py != files_c:
            print('   files differ:\n%s\n---\n%s' % (files_py[:600], files_c[:600]))
print('banner parity: %d differ' % bad)
sys.exit(1 if bad else 0)
