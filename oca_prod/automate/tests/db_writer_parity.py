#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
db_writer_parity.py: oca_public's Python day-store writer (python/oca_db/writer.py, the DataReel 7.5 datareel
module) against oca_prod's C++ one (cpp/bin/oca_db, oca_market_db), on the newest --days days of every database
under DATA/db:

1. export import: each day's export imported by Python into OUT/py, then cpp/bin --check'ed and --export'ed: the
   export must be the source export byte for byte. The same export imported by C++ into OUT/cpp and read by
   Python's reader: its export_text() must be the source too.
2. JSONL feed: the day's objects as oca_public JSONL rows (a CIP-run style feed), cut in two; both halves imported
   by both writers (two batches, the second appending to an open day and with no narratives, so each writer writes
   its own words from the members), the first half again (every row skipped):
   the two days' exports must be equal, and each side reads the other's day.
3. a head behind its data (a day from a Python writer before 7.5b3.post1, which wrote the head after the journal
   commit): the next open moves the head to what the indexes hold, and the C++ check passes.

  db_writer_parity.py --public <oca_public python/ folder> --source DATA --dir OUT [--days 1] [--bin cpp/bin]

Writes only under OUT. Exit 0 = every check equal.
"""

import argparse
import glob
import json
import math
import os
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--source', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--days', type=int, default=1)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin'))
a = ap.parse_args()
sys.path.insert(0, a.public)
from oca_db import reader, writer  # noqa: E402

OUT = os.path.abspath(a.dir)
shutil.rmtree(OUT, ignore_errors=True)
bad = checks = 0


def tool(db, root):
    if db == 'market':
        return [os.path.join(a.bin, 'oca_market_db'), '--root', root]
    return [os.path.join(a.bin, 'oca_db'), '--database', db, '--root', root]


def run(cmd):
    r = subprocess.run(cmd, capture_output=True, text=True, env={**os.environ, 'OCA_DATA': OUT})
    return r.returncode, (r.stdout + r.stderr).strip()


def result(name, ok, why=''):
    global bad, checks
    checks += 1
    if not ok:
        bad += 1
    print('%s %s%s' % ('ok  ' if ok else 'FAIL', name, '' if ok else ': ' + why[:600]))


def newest_export(root, day):
    d = os.path.join(root, 'export', day[:4], day[5:7])
    files = sorted(glob.glob(os.path.join(d, day[8:10] + '.txt')) + glob.glob(os.path.join(d, day[8:10] + '.v*.txt')),
                   key=lambda p: (len(p), p))
    return files[-1] if files else None


def cpp_export_text(db, root, day):
    rc, out = run(tool(db, root) + ['--day', day, '--export'])
    if rc:
        return None, out
    return open(newest_export(root, day), 'rb').read(), out


def rows_of(day):
    """The day's objects as oca_public JSONL rows (the feed shape): references by event id, node as a number."""
    out = []
    for o in day.objects:
        cls = reader.spec.CLASSES[o['class']]
        r = {'class': o['class'], 'event_id': o['event_id']}
        if o['parent']:
            r['parent'] = o['parent']
        for name, t in reader._members(cls):
            if name == 'event_id':
                continue
            v = o[name]
            if t == 'reference':
                v = v[1]
            elif t == 'flag':
                v = None if v < 0 else bool(v)
            r[name] = v
        out.append(json.dumps(r, allow_nan=True))
    return out


for dbroot in sorted(glob.glob(os.path.join(a.source, 'db', '*', 'oodb'))):
    db = os.path.basename(os.path.dirname(dbroot))
    src_root = os.path.dirname(dbroot)
    for day in reader.days(a.source, db)[-a.days:]:
        ex = newest_export(src_root, day)
        if not ex:
            print('skip %s %s: no export' % (db, day))
            continue
        want = open(ex, 'rb').read()
        # 1a. Python import -> C++ check + export
        py_root = os.path.join(OUT, 'py', db)
        try:
            writer.import_export_file(py_root, ex, db)
            rc, out = run(tool(db, py_root) + ['--day', day, '--check'])
            got, why = cpp_export_text(db, py_root, day) if rc == 0 else (None, out)
            result('%s %s: Python import, C++ check + export' % (db, day), got == want, why if got is None else
                   'the C++ export of the Python day differs')
        except writer.WriteError as error:
            result('%s %s: Python import' % (db, day), False, str(error))
        # 1b. C++ import -> Python read
        cpp_root = os.path.join(OUT, 'cpp', 'db', db)
        os.makedirs(cpp_root, exist_ok=True)
        rc, out = run(tool(db, cpp_root) + ['--import', ex])
        txt = reader.Day(os.path.join(OUT, 'cpp'), db, day).export_text().encode('utf-8', 'surrogateescape') if rc == 0 else None
        result('%s %s: C++ import, Python read' % (db, day), txt == want, out if txt is None else 'the Python export differs')
        if db == 'market':
            continue                                     # the market database is oca_prod's own (no JSONL feed)
        # 2. JSONL, two batches each side, then the first half again
        rows = rows_of(reader.Day(a.source, db, day))
        half = len(rows) // 2
        feed = os.path.join(OUT, 'feeds', db)
        os.makedirs(feed, exist_ok=True)
        parts = [os.path.join(feed, 'part1.jsonl'), os.path.join(feed, 'part2.jsonl')]
        with open(parts[0], 'w') as f:
            f.write(''.join(r + '\n' for r in rows[:half]))
        with open(parts[1], 'w') as f:                # the second half with no words: each writer narrates them
            f.write(''.join(json.dumps({**json.loads(r), 'narrative': ''}, allow_nan=True) + '\n' for r in rows[half:]))
        jp, jc = os.path.join(OUT, 'jpy', 'db', db), os.path.join(OUT, 'jcpp', 'db', db)
        errs = []
        for p in parts + parts[:1]:
            _, e = writer.import_feed_file(jp, db, day, p)
            errs += e
            rc, out = run(tool(db, jc) + ['--day', day, '--import-jsonl', p])
            if rc:
                errs.append(out)
        tp, _ = cpp_export_text(db, jp, day)
        tc, why = cpp_export_text(db, jc, day)
        rc, out = run(tool(db, jp) + ['--day', day, '--check'])
        pyread = reader.Day(os.path.join(OUT, 'jcpp'), db, day).export_text().encode('utf-8', 'surrogateescape')
        result('%s %s: JSONL feed, %d rows in two batches + a rerun' % (db, day, len(rows)),
               not errs and rc == 0 and tp is not None and tp == tc and pyread == tc,
               '; '.join(errs) or out if (errs or rc) else 'the Python and C++ feed days differ')

# 3. the crash between the journal commit and the head write
cr = os.path.join(OUT, 'crash', 'settings')
d = writer.day_dir(cr, '2026-11-19')
w = writer.DayWriter(d, '2026-11-19', 'settings')
cls = reader.spec.CLASSES['SettingsDay']
o = writer.defaults(cls)
o.update(event_id='settings:2026-11-19:crash', time_us=1, day='2026-11-19')
w.set_root(w.append(cls, o))
w._write_head = lambda b: None                         # a head behind its data
w.commit()
w.jrnl.close()
w.jrnl = None
w.cmap.close()
w.cmap = None
os.close(w.fd)
w.fd = None
w = writer.DayWriter(d, '2026-11-19', 'settings')
why = w.repaired
w.close()
rc, out = run(tool('settings', cr) + ['--day', '2026-11-19', '--check'])
result('crash before the head write: repaired at the next open, C++ check', bool(why) and rc == 0, why + ' ' + out)

print('db writer parity: %d checks, %d differ' % (checks, bad))
sys.exit(1 if bad else 0)
