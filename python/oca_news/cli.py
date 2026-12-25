# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
python3 -m oca_news fetch     read every source, rate and store the new headlines (prints counts per source)
python3 -m oca_news hot       the hot list of the last 24 hours
python3 -m oca_news breaking [--minutes 120]   the strong headlines of the last minutes -> breaking.json, "ALERT ..."
                              lines for new bearish weight 3 ones (owner 11/23)
python3 -m oca_news learn     the runner / dump cases of the current Coinbase snapshot, and the summary
"""

import argparse
import json
import sys

from . import learn, sources, store
from . import match


def products():
    from oca_apis.providers import registry
    return registry.MarketData().products('USD', order=['coinbase'])


def index_products(live=None, env=None):
    """(rows, note): the products a fetch matches headlines to. A failed products call must not stop the news (sim
    12/23: a Coinbase 503 or 429 ended every fetch before any feed was read): Coinbase, then CoinGecko, then the
    newest market_follow snapshot (var/oca_market/products/<day>.jsonl, its last row per product), then none (the
    headlines are stored unmatched; the rating and the breaking rules read the text alone). note = '' when live."""
    import os
    try:
        if live is not None:
            return live(), ''
        from oca_apis.providers import registry
        return registry.MarketData().products('USD', order=['coinbase', 'coingecko']), ''
    except Exception as e:  # noqa: BLE001 (every provider failed: the snapshot or nothing)
        err = str(e)
    from oca_market import bars
    d = os.path.join(bars.root(env), 'products')
    days = sorted(f for f in os.listdir(d) if f.endswith('.jsonl')) if os.path.isdir(d) else []
    for f in reversed(days):
        last = {}
        with open(os.path.join(d, f), encoding='utf-8') as fh:
            for line in fh:
                try:
                    r = json.loads(line)
                except ValueError:
                    continue
                if isinstance(r, dict) and r.get('product_id'):
                    last[r['product_id']] = r
        if last:
            return list(last.values()), 'products: %s; using the snapshot of %s (%d products)' % (err, f[:-6], len(last))
    return [], 'products: %s; no snapshot either, the headlines are stored unmatched' % err


def main(argv=None, fetch=None, product_rows=None, now_fn=None, live=None):
    p = argparse.ArgumentParser(prog='python3 -m oca_news')
    p.add_argument('cmd', choices=['fetch', 'hot', 'breaking', 'learn'])
    p.add_argument('--minutes', type=int, default=120)
    args = p.parse_args(argv)
    from oca_common import flags
    if args.cmd == 'fetch' and not flags.may_download():
        who = flags.primary_download()
        flags.log('oca_news fetch', 'download', 'skipped', 'primary download is %s' % who)
        print('skipped: %s downloads the news (flags/primary_download); DEV reads its store' % who)
        return 0
    if args.cmd == 'fetch':
        import json as _json
        import os
        if product_rows is not None:
            rows, note = product_rows, ''
        else:
            rows, note = index_products(live)
        if note:
            print(note)
        idx = match.index(rows)
        items, status = sources.fetch_all(get=fetch)
        new = store.add(items, idx)
        by = {}
        for r in new:
            by[r['source']] = by.get(r['source'], 0) + 1
        for st in status:
            print('%-16s %-10s %3d read, %3d new %s' % (st['name'], st['kind'], st['items'], by.get(st['name'], 0),
                                                       '' if st['ok'] else 'ERROR ' + st['error']))
        os.makedirs(store.own_folder(), exist_ok=True)
        with open(os.path.join(store.own_folder(), 'sources_status.json'), 'w') as f:
            _json.dump({'time': __import__('oca_common').clock.stamp(), 'sources': status}, f, indent=1)
        print('new headlines: %d' % len(new))
    elif args.cmd == 'breaking':     # own_folder()/breaking.json; "ALERT ..." lines for new bearish weight 3 ones
        import os
        path = os.path.join(store.own_folder(), 'breaking.json')
        try:
            last = json.load(open(path, encoding='utf-8'))
        except (OSError, ValueError):
            last = None
        alerted = [str(x) for x in (last.get('alerted') or [])] if isinstance(last, dict) and \
            isinstance(last.get('alerted'), list) else []
        now = now_fn() if now_fn else None
        items, fresh = store.breaking(now, args.minutes, alerted)
        alerted += [f['id'] for f in fresh]
        alerted = alerted[-200:]
        os.makedirs(store.own_folder(), exist_ok=True)
        tmp = os.path.join(store.own_folder(), '.breaking.json.tmp')
        with open(tmp, 'w') as f:
            json.dump({'generated': __import__('oca_common').clock.stamp(now), 'window_min': args.minutes,
                       'items': items, 'alerted': alerted}, f, indent=1)
        os.replace(tmp, path)
        print('%d breaking headlines in the last %d min' % (len(items), args.minutes))
        for f in fresh:
            print('ALERT %s: %s (%s)' % (','.join(f['products'] or []) or 'market', f['title'], f['source']))
    elif args.cmd == 'hot':
        for pid, h in list(store.hot().items())[:25]:
            print('%-12s %2d items, %d bearish, %d bullish, net %+d  %s' % (pid, h['items'], h['bearish'],
                                                                           h['bullish'], h['net'], h['last_title'][:70]))
    else:
        if product_rows is not None:
            rows, note = product_rows, ''
        else:
            rows, note = index_products(live)   # the snapshot when the products call fails (sim 12/23: rc 1 in an outage)
        if note:
            print(note)
        if not rows:
            print('learn: skipped, no products')
            return 0
        path, new = learn.save(learn.cases(rows))
        print('%d new cases -> %s' % (len(new), path))
        print(json.dumps(learn.summary(), indent=1))
    return 0
