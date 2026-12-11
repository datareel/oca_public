# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Kraken public market data: the keyless backup for candles, book and ticker (data only, never a broker).
Kraken returns at most the 720 latest bars of an interval, so a long fine-grained history is cut to those.
2 h and 6 h bars have no Kraken interval and are built from 1 h bars.
"""

import datetime

from .. import http, records
from .base import NotProvided, Provider, ProviderError

BASE_URL = 'https://api.kraken.com/0/public'
INTERVAL_MINUTES = {'ONE_MINUTE': 1, 'FIVE_MINUTE': 5, 'FIFTEEN_MINUTE': 15, 'THIRTY_MINUTE': 30,
                    'ONE_HOUR': 60, 'ONE_DAY': 1440}
BUILD_FROM_HOUR = {'TWO_HOUR': 2, 'SIX_HOUR': 6}
SYMBOL_MAP = {'BTC': 'XBT', 'DOGE': 'XDG'}
RATE_PER_SECOND = 1


def kraken_pair(product_id):
    """'BTC-USD' -> 'XBTUSD'."""
    base, _, quote = product_id.upper().partition('-')
    return SYMBOL_MAP.get(base, base) + (quote or 'USD')


class Kraken(Provider):
    name = 'kraken'

    def __init__(self, get=None, now=None):
        self._get = get or http.get_json
        self._now = now or (lambda: datetime.datetime.now(datetime.timezone.utc))
        self._rate = http.budget('api.kraken.com', RATE_PER_SECOND)

    def get(self, path, params):
        if self._get is http.get_json:
            data = http.get_json(BASE_URL + path, params, rate=self._rate)
        else:
            data = self._get(BASE_URL + path, params)
        if data.get('error'):
            raise ProviderError('kraken: ' + '; '.join(data['error']))
        return data.get('result') or {}

    def products(self, quote='USD'):
        raise NotProvided('kraken: products (CoinGecko is the products backup)')

    def candles(self, product_id, granularity, start, end):
        granularity = granularity.upper()
        if granularity in BUILD_FROM_HOUR:
            return _join_hours(self.candles(product_id, 'ONE_HOUR', start, end), BUILD_FROM_HOUR[granularity],
                               product_id, self.name)
        if granularity not in INTERVAL_MINUTES:
            raise ProviderError('kraken: no %s candles' % granularity)
        t0, t1 = int(start.timestamp()), int(end.timestamp())
        res = self.get('/OHLC', {'pair': kraken_pair(product_id), 'interval': INTERVAL_MINUTES[granularity],
                                 'since': t0 - 1})
        bars = next((v for k, v in res.items() if k != 'last'), [])
        out = {}
        for b in bars:
            s = int(b[0])
            if t0 <= s < t1:
                out[s] = records.ordered({
                    'product_id': product_id, 'start': records.utc_iso(s), 'open': float(b[1]),
                    'high': float(b[2]), 'low': float(b[3]), 'close': float(b[4]), 'volume': float(b[6]),
                    'source': self.name}, records.CANDLE)
        return [out[k] for k in sorted(out)]

    def book(self, product_id, limit=250):
        res = self.get('/Depth', {'pair': kraken_pair(product_id), 'count': min(limit, 500)})
        book = next(iter(res.values()), {}) if res else {}
        bids = [(float(b[0]), float(b[1])) for b in book.get('bids') or []]
        asks = [(float(a[0]), float(a[1])) for a in book.get('asks') or []]
        m = records.book_metrics(bids, asks)
        m.update(product_id=product_id, time=records.utc_iso(self._now()), source=self.name)
        return records.ordered(m, records.BOOK)

    def ticker(self, product_ids):
        pairs = {kraken_pair(p): p for p in product_ids}
        res = self.get('/Ticker', {'pair': ','.join(pairs)})
        stamp = records.utc_iso(self._now())
        rows = []
        for key, t in res.items():
            pid = _match_pair(key, pairs)
            if pid:
                rows.append(records.ordered({
                    'product_id': pid, 'price': float(t['c'][0]), 'best_bid': float(t['b'][0]),
                    'best_ask': float(t['a'][0]), 'volume_24h': float(t['v'][1]), 'source': self.name,
                    'timestamp_utc': stamp}, records.TICKER))
        return sorted(rows, key=lambda r: product_ids.index(r['product_id']))


def _match_pair(key, pairs):
    """Kraken answers with its long names (XXBTZUSD for XBTUSD)."""
    if key in pairs:
        return pairs[key]
    for short, pid in pairs.items():
        base, quote = short[:-3], short[-3:]
        if key.endswith(quote) and base in key[:-len(quote)]:
            return pid
    return None


def _join_hours(bars, hours, product_id, source):
    """N-hour bars from 1 h bars, aligned to UTC multiples of N hours; a partial group is kept."""
    groups = {}
    for b in bars:
        t = datetime.datetime.strptime(b['start'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=datetime.timezone.utc)
        key = int(t.timestamp()) // (hours * 3600) * (hours * 3600)
        groups.setdefault(key, []).append(b)
    out = []
    for key in sorted(groups):
        g = groups[key]
        out.append(records.ordered({
            'product_id': product_id, 'start': records.utc_iso(key), 'open': g[0]['open'],
            'high': max(b['high'] for b in g), 'low': min(b['low'] for b in g), 'close': g[-1]['close'],
            'volume': sum(b['volume'] for b in g), 'source': source}, records.CANDLE))
    return out
