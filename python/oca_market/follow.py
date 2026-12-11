# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
market_follow: one pass of the market data download that read-only DEV (and the models) read back
(oca_prod's oca_market_follow twin; the oca_cip_manager runs it every 5 minutes at :02, :07 ...). Only the repo named
in flags/primary_download runs it (oca_run.sh gates it); DEV normally reads what PROD writes.

  products/<ET day>.jsonl                 the Coinbase products snapshot (appended)
  candles/<GRAN>/<ET day>/<P>.jsonl       the CURRENT day's candles, rewritten whole each pass (ONE_HOUR,
                                          FIVE_MINUTE, ONE_DAY), for the universe
  books/<ET day>/<P>.jsonl                the book of each top 10 coin (appended)
  trades/<ET day>/<P>.jsonl               each top 10 coin's last 100 trades summarized (trade_prints.py; appended)
  futures/<ET day>.jsonl                  the Coinbase futures snapshot (appended)
Universe: the CIP candidates, the CIP top 10, the TAM and FAM top 10, BTC-USD and ETH-USD.
Yesterday: a past-day file counts as complete to the bar store, so each pass checks yesterday's ONE_HOUR and
FIVE_MINUTE files and rewrites a file once (the whole day) when it is missing or older than the day's end (the last
pass before midnight would otherwise leave the final bars missing for good; oca_prod does the same).
The first bar of a new day: a current-day read with no bars yet is not a failure (no bar has closed or opened).
"""

from __future__ import annotations

import csv
import datetime
import json
import os

from oca_apis import records
from oca_common import clock, paths

from . import bars, trade_prints

GRANS = ('ONE_HOUR', 'FIVE_MINUTE', 'ONE_DAY')
BAR_SEC = {'ONE_HOUR': 3600, 'FIVE_MINUTE': 300, 'ONE_DAY': 86400}


def _products_of(path, col='Product'):
    if not os.path.exists(path):
        return []
    with open(path) as f:
        return [r[col] for r in csv.DictReader(f) if r.get(col)]


def universe(env=None):
    s = paths.folder('screeners', env)
    top = _products_of(os.path.join(s, 'cip', 'reports', 'cip_daytrade_top10.csv'))
    out = list(dict.fromkeys(['BTC-USD', 'ETH-USD'] + top
                             + _products_of(os.path.join(s, 'cip', 'reports', 'cip_candidates.csv'))
                             + _products_of(os.path.join(s, 'tam', 'reports', 'tam_top10.csv'))
                             + _products_of(os.path.join(s, 'fam', 'reports', 'fam_top10.csv'))))
    return out, top


def _write(path, rows):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + '.tmp'
    with open(tmp, 'w', encoding='utf-8') as f:
        for r in rows:
            f.write(json.dumps(r, allow_nan=True) + '\n')
    os.replace(tmp, path)


def follow_once(market=None, env=None, now=None):
    from oca_apis.providers import registry
    from oca_apis.providers.coinbase import Coinbase
    market = market or registry.MarketData()
    now = now or datetime.datetime.now(datetime.timezone.utc)
    store = bars.BarStore(market, env=env, now=lambda: now)
    root = bars.root(env)
    day = clock.oca_day(now)
    d0 = clock.day_bounds(day)[0]
    stats = {'products': 0, 'candles': 0, 'books': 0, 'futures': 0, 'failed': []}
    prods = market.products('USD', order=['coinbase'])
    store.save_products(prods)
    stats['products'] = len(prods)
    uni, top = universe(env)
    stats['yesterday'] = 0
    yday = day - datetime.timedelta(days=1)
    y0, y1 = clock.day_bounds(yday)
    for pid in uni:
        for g in ('ONE_HOUR', 'FIVE_MINUTE'):
            path = os.path.join(root, 'candles', g, yday.isoformat(), pid + '.jsonl')
            if os.path.exists(path) and os.path.getmtime(path) >= y1.timestamp():
                continue
            try:
                rows = market.candles(pid, g, y0, y1, order=['coinbase', 'kraken'])
            except Exception as error:   # noqa: BLE001
                stats['failed'].append('%s %s yesterday: %s' % (pid, g, str(error)[:80]))
                continue
            _write(path, rows)
            stats['yesterday'] += 1
        for g in GRANS:
            start = d0 if g != 'ONE_DAY' else d0 - datetime.timedelta(days=1)
            try:
                rows = market.candles(pid, g, start, now, order=['coinbase', 'kraken'])
            except Exception as error:   # noqa: BLE001
                if g != 'ONE_DAY' and (now - d0).total_seconds() < BAR_SEC[g]:
                    rows = []                # the new day's first bar: nothing to read yet, not a failure
                else:
                    stats['failed'].append('%s %s: %s' % (pid, g, str(error)[:80]))
                    continue
            rows = [r for r in rows if clock.oca_day(datetime.datetime.strptime(
                r['start'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=clock.UTC)) == day] if g != 'ONE_DAY' else rows
            _write(os.path.join(root, 'candles', g, day.isoformat(), pid + '.jsonl'), rows)
            stats['candles'] += len(rows)
    for pid in top:
        try:
            store.save_book(market.book(pid, order=['coinbase']))
            stats['books'] += 1
        except Exception as error:   # noqa: BLE001
            stats['failed'].append('%s book: %s' % (pid, str(error)[:80]))
    stats['trades'] = 0               # the top 10's last 100 public trades, summarized (trade_prints.py, 11/24)
    pc = Coinbase(now=lambda: now)
    for pid in top:
        try:
            s = trade_prints.summary(pid, pc.trades(pid, 100), records.utc_iso(now))
            path = os.path.join(root, 'trades', day.isoformat(), pid + '.jsonl')
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path, 'a') as f:
                f.write(json.dumps(s) + '\n')
            stats['trades'] += 1
        except Exception as error:   # noqa: BLE001
            stats['failed'].append('%s trades: %s' % (pid, str(error)[:80]))
    try:
        fut = Coinbase(now=lambda: now).futures()
        path = os.path.join(root, 'futures', '%s.jsonl' % day.isoformat())
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'a') as f:
            for r in fut:
                f.write(json.dumps(records.ordered(r, records.FUTURE), allow_nan=True) + '\n')
        stats['futures'] = len(fut)
    except Exception as error:   # noqa: BLE001
        stats['failed'].append('futures: %s' % str(error)[:80])
    return stats


def main(argv=None):
    from oca_common import flags
    if not flags.may_download():
        print('skipped: %s downloads the market data (flags/primary_download)' % flags.primary_download())
        return 0
    s = follow_once()
    print('products %d, candles %d, books %d, futures %d, failed %d' % (
        s['products'], s['candles'], s['books'], s['futures'], len(s['failed'])))
    return 0 if not s['failed'] else 2


if __name__ == '__main__':
    import sys
    sys.exit(main())
