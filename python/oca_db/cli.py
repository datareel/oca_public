# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
python3 -m oca_db feed cip [--reports DIR] [--stamp YYYYMMDD_HHMMSS] [--core NAME]   the newest (or a given) CIP run
python3 -m oca_db feed learn [--day YYYY-MM-DD] [--mode virtual] [--core NAME]        a day's trader ledger
python3 -m oca_db feed outcome --day YYYY-MM-DD --stamp LIST_STAMP                    a validated day
python3 -m oca_db feed realtime|journal|settings [--day D] [--mode M]                 events, the trader journal, settings history
python3 -m oca_db feed news [--day YYYY-MM-DD]                                       the day's headlines, hot list, cases
python3 -m oca_db check FILE                                                          a feed file, every row
python3 -m oca_db days DATABASE                                                       the days PROD's database holds
python3 -m oca_db read DATABASE DAY [--class C] [--product P] [--export] [--json]      a day of PROD's database (reader.py,
                                                                                      the DataReel 7.5 datareel module)
python3 -m oca_db import EXPORT [--root DBDIR]                                         a missing day made from its export
                                                                                      (writer.py, DataReel 7.5 beta 2+)
python3 -m oca_db import-feed DATABASE [--day D] [--file F] [--root DBDIR]             a day's feed appended to its day
Paths come from oca_common (set_vars.sh); feeds go to $OCA_DATA/var/oca_db/<database>/<day>.jsonl.
"""

import argparse
import datetime
import os
import sys
from pathlib import Path

from oca_common import clock, paths

from . import jsonl


def main(argv=None):
    p = argparse.ArgumentParser(prog='python3 -m oca_db')
    sub = p.add_subparsers(dest='cmd', required=True)
    f = sub.add_parser('feed')
    f.add_argument('kind', choices=['cip', 'learn', 'outcome', 'news', 'realtime', 'journal', 'settings'])
    f.add_argument('--reports', type=Path)
    f.add_argument('--stamp')
    f.add_argument('--day')
    f.add_argument('--mode', default='virtual')
    f.add_argument('--core', default='public')
    c = sub.add_parser('check')
    c.add_argument('file')
    d = sub.add_parser('days')
    d.add_argument('database')
    r = sub.add_parser('read')
    r.add_argument('database')
    r.add_argument('day')
    r.add_argument('--class', dest='cls')
    r.add_argument('--product')
    r.add_argument('--export', action='store_true', help='the day as oca_prod\'s text export')
    r.add_argument('--json', action='store_true', help='one JSON object a line')
    im = sub.add_parser('import')
    im.add_argument('export')
    im.add_argument('--root', help='the database folder (default $OCA_DATA/db/<database>)')
    ifd = sub.add_parser('import-feed')
    ifd.add_argument('database')
    ifd.add_argument('--day')
    ifd.add_argument('--file', help='the JSONL file (default the day\'s feed under var/oca_db)')
    ifd.add_argument('--root', help='the database folder (default $OCA_DATA/db/<database>)')
    args = p.parse_args(argv)
    try:
        if args.cmd in ('import', 'import-feed'):
            return _write(args)
        if args.cmd in ('days', 'read'):
            from . import reader
            root = reader.data_root()
            if args.cmd == 'days':
                print('\n'.join(reader.days(root, args.database)))
                return 0
            day = reader.Day(root, args.database, args.day)
            if args.export:
                sys.stdout.write(day.export_text())
                return 0
            objs = day.objects
            if args.cls:
                objs = [o for o in objs if o['class'] == args.cls]
            if args.product:
                objs = [o for o in objs if o in day.of_product(args.product)]
            if args.json:
                import json
                for o in objs:
                    print(json.dumps({k: v for k, v in o.items() if not k.startswith('_')}, allow_nan=True, default=list))
            else:
                print('%s %s: %d objects (%s)' % (args.database, args.day, len(day.objects),
                                                  ', '.join('%s %d' % kv for kv in sorted(day.stats().items()))))
                for o in objs[:50]:
                    print('  %s %s: %s' % (o['class'], o['event_id'], o.get('narrative', '')[:150]))
            return 0
        if args.cmd == 'check':
            for name, n in sorted(jsonl.check(args.file).items()):
                print('%-14s %d' % (name, n))
            return 0
        root = Path(paths.data_root())
        if args.kind == 'cip':
            from .feeds import cip
            reports = args.reports or root / 'screeners' / 'cip' / 'reports'
            stamp = args.stamp or clock.to_et().strftime('%Y%m%d_%H%M%S')
            path, n = cip.feed_run(reports, stamp, args.core)
        elif args.kind == 'learn':
            from .feeds import learn
            day = args.day or clock.oca_day().isoformat()
            ledger = root / 'trading' / 'coinbase' / args.mode / ('%s.jsonl' % day)
            if args.mode == 'virtual_futures':
                path, n = learn.feed_futures_day(ledger, 'coinbase', args.core)
            else:
                path, n = learn.feed_day(ledger, 'coinbase', args.mode, args.core)
        elif args.kind in ('realtime', 'journal', 'settings'):
            day = datetime.date.fromisoformat(args.day) if args.day else clock.oca_day()
            mod = __import__('oca_db.feeds.%s' % args.kind, fromlist=['feed_day'])
            if args.kind == 'journal':
                path, n = mod.feed_day(day, args.mode, args.core)
            elif args.kind == 'realtime':
                path, n = mod.feed_day(day, args.core)
            else:
                path, n = mod.feed_day(day)
        elif args.kind == 'news':
            from .feeds import news
            day = datetime.date.fromisoformat(args.day) if args.day else clock.oca_day()
            (p1, n1), (p2, n2) = news.feed_day(day)
            print('%s: %d new objects' % (p1, n1))
            path, n = p2, n2
        else:
            from .feeds import cip
            if not (args.day and args.stamp):
                raise ValueError('outcome needs --day and --stamp (the replayed list)')
            csv = root / 'screeners' / 'cip' / 'validation' / ('cip_validation_%s.csv' % args.day)
            day, objs = cip.outcome_objects(csv, args.stamp)
            path, n = jsonl.append('cip', datetime.date.fromisoformat(args.day), objs)
    except (ValueError, OSError, RuntimeError) as error:
        print('error: %s' % error, file=sys.stderr)
        return 1
    print('%s: %d new objects' % (path, n))
    return 0


def _write(args):
    """The day writer (writer.py): only a database DEV may write (flags/dev_databases: standalone, or no flag file)."""
    from oca_common import flags

    from . import writer
    if args.cmd == 'import':
        head = open(args.export, 'rb').readline().decode('utf-8', 'replace')
        database = head.split(' database=')[1].split()[0] if ' database=' in head else ''
    else:
        database = args.database
    if database not in spec_databases():
        raise ValueError('unknown database %r' % database)
    if not flags.db_writable(database):
        print('oca_db: %s is read only for DEV (flags/dev_databases): nothing written' % database, file=sys.stderr)
        return 1
    root = Path(args.root) if args.root else Path(paths.data_root()) / 'db' / database
    try:
        if args.cmd == 'import':
            print(writer.import_export_file(root, args.export, database, paths.node()))
            return 0
        day = args.day or clock.oca_day().isoformat()
        feed = args.file or jsonl.feed_path(database, datetime.date.fromisoformat(day))
        line, errors = writer.import_feed_file(root, database, day, feed, paths.node())
    except writer.WriteError as error:
        print('oca_db: %s' % error, file=sys.stderr)
        return 1
    print(line)
    for e in errors:
        print('  ' + e)
    return 1 if errors else 0


def spec_databases():
    from . import spec
    return set(spec.DATABASES)
