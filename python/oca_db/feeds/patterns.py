# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The patterns feed from oca_patterns detections (with outcomes): PatternDay > PatternDetection > PatternOutcome, by
the OCA day of the detection bar.

  patterns:<day>                                  PatternDay
  patterns:<day>:<setup>:<product>:<bar time>     PatternDetection
  ...:outcome                                     PatternOutcome
"""

import datetime

from oca_common import clock

from .. import jsonl


def objects(rows, node=None):
    by_day = {}
    for r in rows:
        t = datetime.datetime.strptime(r['time'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=datetime.timezone.utc)
        by_day.setdefault(clock.oca_day(t), []).append((t, r))
    out = {}
    for day, items in sorted(by_day.items()):
        root = 'patterns:%s' % day
        objs = [jsonl.make('PatternDay', root, time=items[0][0], node=node, src='oca_patterns', day=str(day),
                           detections=len(items), narrative='%d setups detected on %s.' % (len(items), day))]
        for t, r in items:
            did = '%s:%s:%s:%s' % (root, r['setup'], r['product_id'], r['time'])
            objs.append(jsonl.make('PatternDetection', did, root, time=t, node=node, src='oca_patterns',
                                   setup=r['setup'], product_id=r['product_id'], bar_time=r['time'], entry=r['entry'],
                                   stop=r['stop'], target=r['target'], atr=r['atr'], vwap=r.get('vwap'),
                                   regime=r.get('regime', ''), note=r.get('note', ''),
                                   narrative='%s %s at %s: entry %s, stop %s, target %s (%s).' % (
                                       r['product_id'], r['setup'], r['time'], r['entry'], r['stop'], r['target'],
                                       r.get('note', ''))))
            if 'ret_12h' in r:
                objs.append(jsonl.make('PatternOutcome', did + ':outcome', did, time=t, node=node, src='oca_patterns',
                                       ret_4h=r['ret_4h'], ret_12h=r['ret_12h'], mae=r['mae'], mfe=r['mfe'],
                                       first=r['first'],
                                       narrative='After 12 hours %+.2f%% (worst %+.2f%%, best %+.2f%%); %s first.' % (
                                           100 * r['ret_12h'], 100 * r['mae'], 100 * r['mfe'], r['first'])))
        out[day] = objs
    return out


def feed(rows, env=None):
    return [jsonl.append('patterns', day, objs, env) for day, objs in objects(rows).items()]
