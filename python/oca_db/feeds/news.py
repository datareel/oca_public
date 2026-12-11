# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The news and news learning feeds from oca_news's store: NewsDay > NewsItem (one per headline), HotEntry (the hot
list at the feed time), and NewsLearnDay > RunnerCase.

  news:<day>                       NewsDay
  news:<day>:item:<item id>        NewsItem
  news:<day>:hot:<HHMM ET>:<product>   HotEntry
  news_learn:<day>                 NewsLearnDay
  news_learn:<day>:case:<product>  RunnerCase
"""

import datetime
import json
import os

from oca_common import clock

from .. import jsonl


def news_objects(day, items, hot=None, now=None, node=None):
    now = now or datetime.datetime.now(datetime.timezone.utc)
    root = 'news:%s' % day
    out = [jsonl.make('NewsDay', root, time=now, node=node, src='oca_news', day=str(day), items=len(items),
                      sources=sorted({i['source'] for i in items}),
                      narrative='%d headlines on %s from %s.' % (len(items), day,
                                                                  ', '.join(sorted({i['source'] for i in items}))))]
    for i in items:
        out.append(jsonl.make('NewsItem', '%s:item:%s' % (root, i['id']), root, time=now, node=node, src='oca_news',
                              item_id=i['id'], source=i['source'], kind=i['kind'], item_time=i['time'],
                              title=i['title'], url=i['url'], products=i.get('products') or [], tone=i['tone'],
                              weight=i.get('weight') or 0, tags=i.get('tags') or [],
                              narrative='%s (%s, %s%s): %s' % (i['source'], i['tone'], i['kind'],
                                                               (', ' + ' '.join(i['products'])) if i.get('products')
                                                               else '', i['title'])))
    stamp = clock.to_et(now).strftime('%H%M')
    for pid, h in (hot or {}).items():
        out.append(jsonl.make('HotEntry', '%s:hot:%s:%s' % (root, stamp, pid), root, time=now, node=node,
                              src='oca_news', product_id=pid, as_of=clock.stamp(now), items=h['items'],
                              bearish=h['bearish'], bullish=h['bullish'], net=h['net'], tags=h['tags'],
                              last_title=h['last_title'], last_time=h['last_time'],
                              narrative='%s: %d headlines in 24 hours (%d bearish, %d bullish); latest: %s' % (
                                  pid, h['items'], h['bearish'], h['bullish'], h['last_title'])))
    return out


def learn_objects(day, cases, now=None, node=None):
    now = now or datetime.datetime.now(datetime.timezone.utc)
    root = 'news_learn:%s' % day
    out = [jsonl.make('NewsLearnDay', root, time=now, node=node, src='oca_news', day=str(day), cases=len(cases),
                      narrative='%d coins moved 15%% or more on %s.' % (len(cases), day))]
    for c in cases:
        out.append(jsonl.make(
            'RunnerCase', '%s:case:%s' % (root, c['product_id']), root, time=now, node=node, src='oca_news',
            product_id=c['product_id'], direction=c['direction'], move_pct=c['move_pct'],
            items_before=c['items_before'], tones=c['tones'], tags=c['tags'], titles=c['titles'],
            first_item_time=c['first_item_time'],
            narrative='%s %s %+.1f%% in 24 hours with %s before it%s.' % (
                c['product_id'], 'rose' if c['direction'] == 'runner' else 'fell', c['move_pct'],
                '%d headlines' % c['items_before'] if c['items_before'] else 'no headlines',
                (' (' + ', '.join(c['tags']) + ')') if c['tags'] else '')))
    return out


def feed_day(day, env=None):
    from oca_news import learn, store
    items = store.read_day(day, env)
    now = datetime.datetime.now(datetime.timezone.utc)
    hot = store.hot(now, 24, env) if day == clock.oca_day(now) else None
    p1 = jsonl.append('news', day, news_objects(day, items, hot, now), env)
    path = os.path.join(store.own_folder(env), 'learn', '%s.jsonl' % day.isoformat())
    cases = []
    if os.path.exists(path):
        with open(path) as f:
            cases = [json.loads(line) for line in f if line.strip()]
    p2 = jsonl.append('news_learn', day, learn_objects(day, cases, now), env)
    return p1, p2
