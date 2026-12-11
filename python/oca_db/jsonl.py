# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The feed files oca_prod imports: $OCA_DATA/var/oca_db/<database>/<YYYY-MM-DD>.jsonl, one object per line in the
spec's key order, json.dumps(allow_nan=True). Rows are appended (a CIP run every 15 minutes adds its objects);
an event id already in the day's file is skipped, as oca_prod's import does, so a feed can be run again.
The folder is under var/ (temporary): the durable copy is oca_prod's database and its text export.
"""

import datetime
import json
import math
import os

from oca_common import paths

from . import spec


def feed_path(database, day, env=None):
    return os.path.join(paths.folder('var', env), 'oca_db', database, '%s.jsonl' % day.isoformat())


def clean(value, t):
    """A value in its member type's JSON form (NaN for a missing number, null for a missing flag)."""
    if t == 'f64':
        if value is None or value == '' or (isinstance(value, float) and math.isnan(value)):
            return float('nan')
        if isinstance(value, bool):
            return float(value)
        try:
            return float(value)
        except (TypeError, ValueError):
            return float('nan')
    if t == 'i64':
        if value is None or (isinstance(value, float) and math.isnan(value)):
            return -1
        return int(value)
    if t == 'flag':
        if value is None or (isinstance(value, float) and math.isnan(value)) or value == '':
            return None
        if isinstance(value, str):
            return value.strip().lower() in ('true', '1', 'yes')
        return bool(value)
    if t in ('string', 'reference'):
        if value is None or (isinstance(value, float) and math.isnan(value)):
            return ''
        return str(value)
    if t == 'list':
        return [str(v) for v in (value or [])]
    if t == 'numbers':
        return [float('nan') if v is None else float(v) for v in (value or [])]
    raise ValueError(t)


def make(cls_name, event_id, parent=None, narrative='', time=None, node=None, src='', **members):
    """One object row in key order, values cleaned to their types. Unknown members raise ValueError."""
    cls = spec.CLASSES[cls_name]
    bad = [k for k in members if k not in cls.types]
    if bad:
        raise ValueError('%s: not members: %s' % (cls_name, ', '.join(bad)))
    when = time or datetime.datetime.now(datetime.timezone.utc)
    row = {'class': cls_name, 'event_id': event_id}
    if parent:
        row['parent'] = parent
    row.update(time_us=int(when.timestamp() * 1_000_000), node=node or paths.node(), src=src, src_off=-1)
    for m, t in cls.members:
        if m in members:
            row[m] = clean(members[m], t)
    row['narrative'] = narrative or ''
    spec.check_row(row)
    return row


def read(path):
    if not os.path.exists(path):
        return []
    with open(path, encoding='utf-8') as f:
        return [json.loads(line) for line in f if line.strip()]


def append(database, day, rows, env=None):
    """Append the rows not yet in the day's file (by event id), after checking each. Returns (path, written).
    DEV is read only on PROD's databases (flags/dev_databases): nothing is written unless the database is listed
    'standalone' there (then this root gets its own copy), or the flag file does not exist."""
    from oca_common import flags
    path = feed_path(database, day, env)
    if not flags.db_writable(database, env):
        flags.log('oca_db feed', 'database %s' % database, 'skipped', 'DEV read only (flags/dev_databases)', env)
        return path, 0
    seen = {r['event_id'] for r in read(path)}
    new = []
    for r in rows:
        cls = spec.check_row(r)
        if cls.database != database:
            raise ValueError('%s belongs to %s, not %s' % (cls.name, cls.database, database))
        if r['event_id'] not in seen:
            seen.add(r['event_id'])
            new.append(r)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, 'a', encoding='utf-8') as f:
        for r in new:
            f.write(json.dumps(r, allow_nan=True) + '\n')
    return path, len(new)


def check(path):
    """Every row valid, every parent before its child. Returns the count of objects per class."""
    seen, counts = set(), {}
    for i, r in enumerate(read(path), 1):
        try:
            cls = spec.check_row(r)
        except ValueError as error:
            raise ValueError('%s line %d: %s' % (path, i, error))
        if r.get('parent') and r['parent'] not in seen:
            raise ValueError('%s line %d: parent %s not before its child' % (path, i, r['parent']))
        seen.add(r['event_id'])
        counts[cls.name] = counts.get(cls.name, 0) + 1
    return counts
