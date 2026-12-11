# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
prod_cache: the market data PROD downloaded, read only (owner 11/18: PROD does every download; DEV reads). DEV's
MarketData uses it alone when flags/primary_download names another repo. It never calls a vendor and never writes.

  products(quote)          the newest snapshot in $MAIN/var/oca_market/products/<ET day>.jsonl (today, else yesterday)
  candles(p, gran, s, e)   the day files $MAIN/var/oca_market/candles/<GRAN>/<day>/<p>.jsonl (PROD writes the current
                           day too, rewriting it as bars close)
  book(p)                  the last row of $MAIN/var/oca_market/books/<day>/<p>.jsonl
  futures()                the newest snapshot in $MAIN/var/oca_market/futures/<day>.jsonl
"""

import datetime
import json
import os

from oca_common import clock, flags

from .base import Provider, ProviderError


def _read(path):
    if not os.path.exists(path):
        return []
    with open(path, encoding='utf-8') as f:
        return [json.loads(line) for line in f if line.strip()]


def _parse(ts):
    return datetime.datetime.strptime(ts[:19], '%Y-%m-%dT%H:%M:%S').replace(tzinfo=datetime.timezone.utc)


class ProdCache(Provider):
    name = 'prod_cache'

    def __init__(self, root=None, now=None):
        self.root = os.path.join(root or flags.main_root(), 'var', 'oca_market')
        self._now = now or (lambda: datetime.datetime.now(datetime.timezone.utc))

    def _newest(self, folder):
        today = clock.oca_day(self._now())
        for day in (today, today - datetime.timedelta(days=1)):
            rows = _read(os.path.join(self.root, folder, '%s.jsonl' % day))
            if rows:
                last = max(r.get('timestamp_utc') or '' for r in rows)
                return [r for r in rows if (r.get('timestamp_utc') or '') == last]
        raise ProviderError('prod_cache: no %s snapshot in %s' % (folder, self.root))

    def products(self, quote='USD'):
        rows = [r for r in self._newest('products') if not quote or (r.get('quote') or '').upper() == quote.upper()]
        return [dict(r, source=self.name) for r in rows]

    def futures(self):
        return [dict(r, source=self.name) for r in self._newest('futures')]

    def candles(self, product_id, granularity, start, end):
        out = {}
        day, last = clock.oca_day(start), clock.oca_day(end - datetime.timedelta(microseconds=1))
        while day <= last:
            for r in _read(os.path.join(self.root, 'candles', granularity.upper(), day.isoformat(),
                                        product_id + '.jsonl')):
                t = _parse(r['start'])
                if start <= t < end:
                    out[r['start']] = dict(r, source=self.name)
            day += datetime.timedelta(days=1)
        return [out[k] for k in sorted(out)]

    def book(self, product_id, limit=250):
        today = clock.oca_day(self._now())
        rows = _read(os.path.join(self.root, 'books', today.isoformat(), product_id + '.jsonl'))
        if not rows:
            raise ProviderError('prod_cache: no book of %s today' % product_id)
        return dict(rows[-1], source=self.name)
