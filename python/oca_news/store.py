# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The news store: $OCA_DATA/var/oca_news/<day>.jsonl, one NEWS row per headline (the OCA day of its time), each
headline once (by id). The hot list is built from the last 24 hours: per coin, how many headlines, their tones and
the latest one. Headlines and links only; the store is a temporary cache (the durable copy is oca_prod's News DB).
"""

from __future__ import annotations

import datetime
import json
import os

from oca_common import clock, paths

from . import match, rating

NEWS = ['id', 'source', 'kind', 'time', 'title', 'url', 'products', 'tone', 'weight', 'tags']


def folder(env=None):
    """Where headlines are READ: PROD's store (the main root) when DEV is read only, else this root's."""
    from oca_common import flags
    if not flags.may_download(env):
        return os.path.join(flags.main_root(env), 'var', 'oca_news')
    return own_folder(env)


def own_folder(env=None):
    """This root's oca_news folder (DEV's own files: the learning cases, the sources status)."""
    return os.path.join(paths.folder('var', env), 'oca_news')


def _parse(ts):
    return datetime.datetime.strptime(ts, '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=datetime.timezone.utc)


def day_file(day, env=None):
    return os.path.join(folder(env), '%s.jsonl' % day.isoformat())


def read_day(day, env=None):
    path = day_file(day, env)
    if not os.path.exists(path):
        return []
    with open(path, encoding='utf-8') as f:
        return [json.loads(line) for line in f if line.strip()]


def enrich(item, idx):
    r = rating.rate(item['title'], item.get('kind', 'news'))
    out = {k: item.get(k) for k in ('id', 'source', 'kind', 'time', 'title', 'url')}
    names = match.coins(item['title'], idx)
    for sym in item.get('coins') or []:          # the coins the source itself tagged (CryptoPanic, CryptoCompare)
        pid = idx['symbol'].get(sym.upper())
        if pid and pid not in names:
            names.append(pid)
    for comp in (item.get('extra') or {}).get('components') or []:   # a status incident's affected assets
        pid = idx['symbol'].get(str(comp).strip().upper())
        if pid and pid not in names:
            names.append(pid)
    out.update(products=names, tone=r['tone'], weight=r['weight'], tags=r['tags'])
    return out


def add(items, idx, now=None, env=None):
    """Rate, match and store new headlines. Returns the rows written. Refused when DEV is read only (PROD's store)."""
    from oca_common import flags
    if not flags.may_download(env):
        raise PermissionError('oca_news: PROD downloads the news (flags/primary_download); DEV reads its store')
    now = now or datetime.datetime.now(datetime.timezone.utc)
    by_day = {}
    for it in items:
        when = _parse(it['time']) if it.get('time') else now
        if not it.get('time'):
            it = dict(it, time=when.strftime('%Y-%m-%dT%H:%M:%SZ'))
        by_day.setdefault(clock.oca_day(when), []).append(it)
    written = []
    for day, its in by_day.items():
        seen = {r['id'] for r in read_day(day, env)}
        new = []
        for it in its:
            if it['id'] in seen:
                continue
            seen.add(it['id'])
            new.append(enrich(it, idx))
        if new:
            os.makedirs(folder(env), exist_ok=True)
            with open(day_file(day, env), 'a', encoding='utf-8') as f:
                for r in new:
                    f.write(json.dumps({k: r.get(k) for k in NEWS}) + '\n')
            written += new
    return written


def recent(now=None, hours=24, env=None):
    now = now or datetime.datetime.now(datetime.timezone.utc)
    lo = now - datetime.timedelta(hours=hours)
    out = []
    d = clock.oca_day(lo)
    while d <= clock.oca_day(now):
        out += [r for r in read_day(d, env) if r.get('time') and lo <= _parse(r['time']) <= now]
        d += datetime.timedelta(days=1)
    return sorted(out, key=lambda r: r['time'])


def breaking(now=None, minutes=120, alerted=(), env=None):
    """(items, fresh_alerts): the strong headlines (weight 2+) of the last `minutes`, newest last, each with
    market_wide (BTC matched, a Coinbase status notice, or a sell-off headline with no coin); fresh_alerts = the bearish
    ones not in `alerted` that name a coin with weight 3 (hack, delisting, insolvency), come from Coinbase status, or
    name no coin with weight 3 outage / insolvency words (an exchange halting withdrawals, sim 12/23) (owner 11/23: "The news should be reviewed at all times looking for breaking stories"; oca_prod twin)."""
    now = now or datetime.datetime.now(datetime.timezone.utc)
    lo = now - datetime.timedelta(minutes=minutes)
    items, fresh = [], []
    for r in recent(now, 24, env):
        if _parse(r['time']) < lo:
            continue
        w = r.get('weight')
        if not isinstance(w, (int, float)) or w < 2:
            continue
        prods = r.get('products')
        coins = isinstance(prods, list) and bool(prods)
        cb = r.get('source') == 'coinbase_status'
        tags = r.get('tags') or []
        # an exchange halting withdrawals or going under names no coin and moves them all (sim 12/23)
        venue = not coins and w >= 3 and r.get('tone') == 'bearish' and ('outage' in tags or 'insolvency' in tags)
        wide = (coins and 'BTC-USD' in prods) or cb or (not coins and 'selloff' in tags) or venue
        o = {k: r.get(k) for k in ('id', 'time', 'source', 'title', 'url', 'tone', 'weight', 'tags', 'products')}
        o['market_wide'] = wide
        items.append(o)
        if r.get('tone') == 'bearish' and ((coins and w >= 3) or cb or venue) and str(r.get('id') or '') not in alerted:
            fresh.append(o)
    return items, fresh


def hot(now=None, hours=24, env=None):
    """{product_id: {'items', 'bearish', 'bullish', 'net', 'tags', 'last_title', 'last_time'}}, busiest first."""
    out = {}
    for r in recent(now, hours, env):
        for p in r.get('products') or []:
            h = out.setdefault(p, {'items': 0, 'bearish': 0, 'bullish': 0, 'net': 0, 'tags': [], 'last_title': '',
                                   'last_time': ''})
            h['items'] += 1
            sign = -1 if r['tone'] == 'bearish' else 1 if r['tone'] == 'bullish' else 0
            if sign < 0:
                h['bearish'] += 1
            elif sign > 0:
                h['bullish'] += 1
            h['net'] += sign * (r.get('weight') or 0)
            h['tags'] = sorted(set(h['tags']) | set(r.get('tags') or []))
            h['last_title'], h['last_time'] = r['title'], r['time']
    return dict(sorted(out.items(), key=lambda kv: (-kv[1]['items'], kv[0])))
