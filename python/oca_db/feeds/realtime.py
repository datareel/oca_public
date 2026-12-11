# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The realtime events feed: OSA's realtime days for 24/7 crypto, one OCA day's event stream.

  realtime:<day>                                         RealtimeDay
  realtime:<day>:market:<product>:<kind>:<event time>    MarketEvent  (from the day's product snapshots)
  realtime:<day>:trader:<api>:<mode>:<n>                 TraderEvent  (every ledger line but cycle_ok and goal)
  realtime:<day>:service:<manager>:<job>:<start>         ServiceStatus (every manager run, from history.jsonl)

Market events, from consecutive Coinbase product snapshots (var/oca_market/products/<day>.jsonl):
  move          the 24 hour change crosses +-10%, +-20%, +-30% (each level once a day)
  listing       a product first seen with `new` true
  status        trading_disabled / cancel_only / limit_only / post_only / status change
Crypto-only: no sessions, halts or short-sale rules; a status change is the venue's own (Coinbase product status).
"""

import datetime
import json
import os

from oca_common import clock, paths

from .. import jsonl

MOVE_LEVELS = (10.0, 20.0, 30.0)
STATUS_KEYS = ('status', 'trading_disabled', 'cancel_only', 'limit_only', 'post_only')


def _t(stamp):
    return datetime.datetime.strptime(stamp[:19], '%Y-%m-%dT%H:%M:%S').replace(tzinfo=datetime.timezone.utc)


def market_events(rows):
    """MarketEvent dicts from PRODUCT snapshot rows (oldest first)."""
    seen, crossed, out = {}, set(), []
    for r in rows:
        pid, ts = r.get('product_id'), r.get('timestamp_utc') or ''
        if not pid or not ts:
            continue
        ch = r.get('change_24h_pct')
        if ch is not None and ch == ch:
            for lv in MOVE_LEVELS:
                for sign in (1, -1):
                    key = (pid, sign * lv)
                    if key not in crossed and sign * ch >= lv:
                        crossed.add(key)
                        out.append({'product_id': pid, 'event_time': ts, 'kind': 'move', 'price': r.get('price'),
                                    'change_pct': ch, 'value': sign * lv,
                                    'note': '%s %s %g%% over 24 hours' % (pid, 'up' if sign > 0 else 'down', lv)})
        prev = seen.get(pid)
        if prev is None and r.get('new'):
            out.append({'product_id': pid, 'event_time': ts, 'kind': 'listing', 'price': r.get('price'),
                        'change_pct': ch, 'value': None, 'note': '%s is a new Coinbase listing' % pid})
        if prev is not None:
            diff = [k for k in STATUS_KEYS if prev.get(k) != r.get(k)]
            if diff:
                out.append({'product_id': pid, 'event_time': ts, 'kind': 'status', 'price': r.get('price'),
                            'change_pct': ch, 'value': None,
                            'note': ', '.join('%s %s -> %s' % (k, prev.get(k), r.get(k)) for k in diff)})
        seen[pid] = r
    return out


def objects(day, products=(), ledgers=(), managers=(), node=None):
    """ledgers: [(api, mode, core, [ledger records])]; managers: [(name, [history records])]."""
    root = 'realtime:%s' % day
    now = datetime.datetime.now(datetime.timezone.utc)
    ev = []
    for e in market_events(list(products)):
        ev.append(jsonl.make('MarketEvent', '%s:market:%s:%s:%s' % (root, e['product_id'], e['kind'], e['event_time']),
                             root, time=_t(e['event_time']), node=node, src='products', **e, narrative=e['note']))
    for api, mode, core, recs in ledgers:
        n = 0
        for r in recs:
            if r.get('event') in ('cycle_ok', 'goal'):
                continue
            n += 1
            when = datetime.datetime.fromisoformat(r['time']).replace(tzinfo=clock.ET) if r.get('time') else now
            pid = r.get('product') or (r.get('intent') or {}).get('product') or ''
            cid = r.get('client_order_id') or (r.get('intent') or {}).get('client_order_id') or ''
            detail = {k: v for k, v in r.items() if k not in ('time', 'event', 'product')}
            ev.append(jsonl.make('TraderEvent', '%s:trader:%s:%s:%d' % (root, api, mode, n), root, time=when,
                                 node=node, src='ledger', api=api, mode=mode, core=core, event_time=clock.stamp(when),
                                 event=r['event'], product_id=pid, client_order_id=cid,
                                 detail=json.dumps(detail, sort_keys=True, default=str)[:2000],
                                 narrative='%s %s %s %s' % (mode, r['event'], pid, r.get('reason') or '')))
    for name, hist in managers:
        for h in hist:
            if 'start' not in h:
                continue
            when = datetime.datetime.fromtimestamp(h['start'], datetime.timezone.utc)
            if clock.oca_day(when) != day:
                continue
            state = 'ok' if h.get('rc') in (0, 2) else 'failed'
            ev.append(jsonl.make('ServiceStatus', '%s:service:%s:%s:%.0f' % (root, name.replace('/', '.'), h['job'],
                                                                             h['start']), root, time=when, node=node,
                                 src='history.jsonl', service=name, event_time=clock.stamp(when), job=h['job'],
                                 state=state, rc=h.get('rc'), seconds=round(h['end'] - h['start'], 2),
                                 detail=h.get('why', ''),
                                 narrative='%s %s %s (rc %s, %.0f s)' % (name, h['job'], state, h.get('rc'),
                                                                        h['end'] - h['start'])))
    head = jsonl.make('RealtimeDay', root, time=now, node=node, src='oca_db', day=str(day), events=len(ev),
                      narrative='%d realtime events on %s.' % (len(ev), day))
    return [head] + ev


def feed_day(day, core='public', env=None):
    var = paths.folder('var', env)
    prod_path = os.path.join(var, 'oca_market', 'products', '%s.jsonl' % day)
    products = [json.loads(x) for x in open(prod_path)] if os.path.exists(prod_path) else []
    ledgers = []
    trading = paths.folder('trading', env)
    for mode in ('virtual', 'virtual_futures', 'paper', 'live'):
        p = os.path.join(trading, 'coinbase', mode, '%s.jsonl' % day)
        if os.path.exists(p):
            ledgers.append(('coinbase', mode, core, [json.loads(x) for x in open(p) if x.strip()]))
    managers = []
    root = var
    for dirpath, dirs, files in sorted(os.walk(root)):          # sorted: os.walk order is not fixed (oca_prod)
        if 'history.jsonl' in files and os.path.basename(os.path.dirname(dirpath)) != 'oca_db' and \
                'oca_' in dirpath and 'manager' in dirpath:
            name = os.path.relpath(dirpath, root)
            managers.append((name, [json.loads(x) for x in open(os.path.join(dirpath, 'history.jsonl')) if x.strip()]))
    managers.sort(key=lambda m: m[0])
    return jsonl.append('realtime', day, objects(day, products, ledgers, managers), env)
