# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The settings history feed: a snapshot of every OCA settings file whenever its content changed since the last
snapshot, with one SettingsChange per changed top-level key (never a secret: TradeSettings refuses secret-like keys,
and files that look like key files are never read).

  settings:<day>                           SettingsDay
  settings:<day>:snap:<file>:<sha1>        SettingsSnapshot (the file's text)
  ...:change:<key>                         SettingsChange   (old and new as JSON text; '' when added / removed)

Files: $OCA_DATA/trading/trade_settings.json, $OCA_DATA/etc/**/*.json, $OCA_DATA/cores/registry.json, cores/*/core.json.
The last snapshot of each file is kept in $OCA_DATA/var/oca_db/settings/last/ to diff against.
"""

import datetime
import glob
import hashlib
import json
import os
import re

from oca_common import paths

from .. import jsonl

SECRET = re.compile(r'key|secret|token|password', re.IGNORECASE)


def files(env=None):
    root = paths.data_root(env)
    out = [os.path.join(paths.folder('trading', env), 'trade_settings.json'),
           os.path.join(root, 'cores', 'registry.json')]
    out += glob.glob(os.path.join(paths.folder('etc', env), '**', '*.json'), recursive=True)
    out += glob.glob(os.path.join(root, 'cores', '*', 'core.json'))
    return sorted(p for p in set(out) if os.path.isfile(p) and not SECRET.search(os.path.basename(p)))


def objects(day, env=None, now=None, node=None):
    now = now or datetime.datetime.now(datetime.timezone.utc)
    root = paths.data_root(env)
    last_dir = os.path.join(paths.folder('var', env), 'oca_db', 'settings', 'last')
    os.makedirs(last_dir, exist_ok=True)
    head = 'settings:%s' % day
    out, saved = [], []
    for path in files(env):
        text = open(path, encoding='utf-8').read()
        sha = hashlib.sha1(text.encode()).hexdigest()
        rel = os.path.relpath(path, root)
        last = os.path.join(last_dir, rel.replace(os.sep, '__'))
        old = open(last, encoding='utf-8').read() if os.path.exists(last) else None
        if old == text:
            continue
        snap = '%s:snap:%s:%s' % (head, rel, sha[:12])
        out.append(jsonl.make('SettingsSnapshot', snap, head, time=now, node=node, src=rel, file=rel, sha1=sha,
                              text=text, snap_time=now.strftime('%Y-%m-%dT%H:%M:%SZ'),
                              narrative='%s %s.' % (rel, 'first snapshot' if old is None else 'changed')))
        try:
            a = json.loads(old) if old else {}
            b = json.loads(text)
        except ValueError:
            a, b = {}, {}
        if isinstance(a, dict) and isinstance(b, dict) and old is not None:
            for k in sorted(set(a) | set(b)):
                if a.get(k) != b.get(k) and not SECRET.search(k):
                    o = '' if k not in a else json.dumps(a[k], sort_keys=True)
                    n = '' if k not in b else json.dumps(b[k], sort_keys=True)
                    out.append(jsonl.make('SettingsChange', '%s:change:%s' % (snap, k), snap, time=now, node=node,
                                          src=rel, file=rel, key=k, old=o, new=n,
                                          narrative='%s: %s %s -> %s' % (rel, k, o or '(none)', n or '(removed)')))
        saved.append((last, text))
    if out:
        out.insert(0, jsonl.make('SettingsDay', head, time=now, node=node, src='oca_db', day=str(day),
                                 narrative='Settings changes on %s.' % day))
    return out, saved


def feed_day(day, env=None):
    objs, saved = objects(day, env)
    res = jsonl.append('settings', day, objs, env) if objs else (jsonl.feed_path('settings', day, env), 0)
    for last, text in saved:            # only after the feed is written
        with open(last, 'w', encoding='utf-8') as f:
            f.write(text)
    return res
