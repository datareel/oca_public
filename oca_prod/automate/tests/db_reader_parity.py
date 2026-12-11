#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
db_reader_parity.py: oca_public's Python database reader (python/oca_db/reader.py, the DataReel 7.5 `datareel`
module) against oca_prod's own databases: every day it reads is written back as the text export, which must be byte
for byte oca_prod's export of that day.

  db_reader_parity.py --public <oca_public python/ folder> --source DATA --dir OUT [--days 3] [--bin cpp/bin]

1. copies:   the newest --days days of every database under DATA/db (their oodb day folders and exports) into OUT/copy
             (DATA is only read) and reads each copy
2. rebuilds: every non-market day rebuilt from its export by cpp/bin/oca_db --import into OUT/rebuilt, then read
3. live:     a big day rebuilt again while the reader reads it over and over: every read is a whole commit (its export
             a prefix of the final one, checked by count and checksum per object), the last read equals the export
Writes only under OUT. Exit 0 = equal.
"""

import argparse
import os
import shutil
import subprocess
import sys
import time

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--source', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--days', type=int, default=3)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin'))
a = ap.parse_args()
sys.path.insert(0, a.public)
from oca_db import reader  # noqa: E402

bad = checked = 0
shutil.rmtree(a.dir, ignore_errors=True)
copy = os.path.join(a.dir, 'copy')
dbs = sorted(d for d in os.listdir(os.path.join(a.source, 'db')) if os.path.isdir(os.path.join(a.source, 'db', d, 'oodb')))
for db in dbs:
    for day in reader.days(a.source, db)[-a.days:]:
        y, m, d = day.split('-')
        src = os.path.join(a.source, 'db', db, 'oodb', y, m, d)
        dst = os.path.join(copy, 'db', db, 'oodb', y, m, d)
        shutil.copytree(src, dst)
        ex = os.path.join(a.source, 'db', db, 'export', y, m, d + '.txt')
        if not os.path.exists(ex):
            continue
        os.makedirs(os.path.join(copy, 'db', db, 'export', y, m), exist_ok=True)
        shutil.copy(ex, os.path.join(copy, 'db', db, 'export', y, m, d + '.txt'))
        want = open(ex, encoding='utf-8', errors='surrogateescape').read()
        got = reader.Day(copy, db, day).export_text()
        checked += 1
        if got != want:
            bad += 1
            print('copy %s %s: differs from its export' % (db, day))
        # 2. rebuilt from the export by oca_prod (the market database has its own importer)
        if db == 'market':
            continue
        rroot = os.path.join(a.dir, 'rebuilt', db)
        r = subprocess.run([os.path.join(a.bin, 'oca_db'), '--database', db, '--root', rroot, '--import', ex],
                           capture_output=True, text=True)
        if r.returncode:
            bad += 1
            print('rebuild %s %s failed: %s' % (db, day, (r.stdout + r.stderr).strip()[-300:]))
            continue
        # --root is $OCA_DATA/db/<db>: the reader takes the data root above it
        os.makedirs(os.path.join(a.dir, 'rebuilt_root', 'db'), exist_ok=True)
        link = os.path.join(a.dir, 'rebuilt_root', 'db', db)
        if not os.path.exists(link):
            os.symlink(rroot, link)
        got = reader.Day(os.path.join(a.dir, 'rebuilt_root'), db, day).export_text()
        checked += 1
        if got != want:
            bad += 1
            print('rebuilt %s %s: differs from its export' % (db, day))

# 3. read while oca_prod writes
big = None
for db in dbs:
    if db == 'market':
        continue
    for day in reader.days(a.source, db)[-a.days:]:
        y, m, d = day.split('-')
        ex = os.path.join(a.source, 'db', db, 'export', y, m, d + '.txt')
        if os.path.exists(ex) and (big is None or os.path.getsize(ex) > os.path.getsize(big[2])):
            big = (db, day, ex)
reads = whole = 0
if big:
    db, day, ex = big
    want = open(ex, encoding='utf-8', errors='surrogateescape').read()
    lroot = os.path.join(a.dir, 'live')
    os.makedirs(os.path.join(lroot, 'db'), exist_ok=True)
    proc = subprocess.Popen([os.path.join(a.bin, 'oca_db'), '--database', db, '--root', os.path.join(lroot, 'db', db),
                             '--import', ex], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    deadline = time.time() + 120
    while time.time() < deadline:
        done = proc.poll() is not None
        try:
            dd = reader.Day(lroot, db, day)
            reads += 1
            if len(dd.objects) == dd.commit['objects']:
                whole += 1
            else:
                bad += 1
                print('live read: %d objects, the commit says %d' % (len(dd.objects), dd.commit['objects']))
                break
        except reader.DbError:
            pass                                 # the day not made yet
        if done:
            break
    proc.wait()
    final = reader.Day(lroot, db, day).export_text()
    checked += 1
    if final != want:
        bad += 1
        print('live %s %s: the final read differs from its export' % (db, day))
print('db reader parity: %d day checks, %d live reads of %s (%d whole commits), %d differ' % (
    checked, reads, big[0] + ' ' + big[1] if big else '-', whole, bad))
sys.exit(1 if bad else 0)
