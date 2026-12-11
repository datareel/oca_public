# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Coinbase Advanced Trade public market data (no key, no SDK): the primary OCA data source and the venue the
traders trade on. Endpoints (https://api.coinbase.com/api/v3/brokerage/market/...):

  products                        every spot product with price, 24 h change and volume, status flags, increments
  products/{id}/candles           OHLCV bars, at most 350 a request (split here), newest first (sorted here)
  product_book                    bids and asks of price + size
  products/{id}/ticker            the last trades and best bid / ask

Product status flags matter to the traders and the virtual broker: trading_disabled, cancel_only, limit_only,
post_only (an order the venue would refuse is refused in the virtual broker too).
"""

import datetime

from .. import http, records
from .base import Provider, ProviderError

BASE_URL = 'https://api.coinbase.com/api/v3/brokerage/market'
MAX_CANDLES = 350
# Coinbase public endpoints: about 10 requests a second per IP; stay under it
RATE_PER_SECOND = 8


class Coinbase(Provider):
    name = 'coinbase'

    def __init__(self, get=None, now=None):
        self._get = get or http.get_json
        self._now = now or (lambda: datetime.datetime.now(datetime.timezone.utc))
        self._rate = http.budget('api.coinbase.com', RATE_PER_SECOND)

    def get(self, path, params=None):
        if self._get is http.get_json:
            return http.get_json(BASE_URL + path, params, rate=self._rate)
        return self._get(BASE_URL + path, params)

    def products(self, quote='USD'):
        data = self.get('/products', {'product_type': 'SPOT', 'get_all_products': 'true'})
        stamp = records.utc_iso(self._now())
        rows = []
        for p in data.get('products') or []:
            if quote and (p.get('quote_currency_id') or '').upper() != quote.upper():
                continue
            price = records.num(p.get('price'))
            volume = records.num(p.get('volume_24h'))
            qv = records.num(p.get('approximate_quote_24h_volume'))
            if qv != qv:
                qv = price * volume
            rows.append(records.ordered({
                'product_id': p.get('product_id'),
                'symbol': p.get('base_display_symbol') or p.get('base_currency_id'),
                'name': p.get('base_name', ''),
                'quote': p.get('quote_currency_id'),
                'price': price,
                'change_24h_pct': records.num(p.get('price_percentage_change_24h')),
                'volume_24h': volume,
                'quote_volume_24h': qv,
                'volume_change_24h_pct': records.num(p.get('volume_percentage_change_24h')),
                'status': p.get('status', ''),
                'trading_disabled': bool(p.get('trading_disabled') or p.get('is_disabled')),
                'cancel_only': bool(p.get('cancel_only')),
                'limit_only': bool(p.get('limit_only')),
                'post_only': bool(p.get('post_only')),
                'new': bool(p.get('new')),
                'base_increment': records.num(p.get('base_increment')),
                'quote_increment': records.num(p.get('quote_increment')),
                'base_min_size': records.num(p.get('base_min_size')),
                'source': self.name,
                'timestamp_utc': stamp,
            }, records.PRODUCT))
        rows.sort(key=lambda r: -(r['quote_volume_24h'] if r['quote_volume_24h'] == r['quote_volume_24h'] else -1))
        return rows

    def futures(self):
        """Coinbase US derivatives (FCM): FUTURE rows. A contract expiring after 2080 is a perpetual-style future
        (Coinbase's US perps, funded hourly). Margin rates are fractions of the notional, per side."""
        data = self.get('/products', {'product_type': 'FUTURE', 'limit': 500})
        stamp = records.utc_iso(self._now())
        rows = []
        for p in data.get('products') or []:
            f = p.get('future_product_details') or {}
            im, om = f.get('intraday_margin_rate') or {}, f.get('overnight_margin_rate') or {}
            expiry = f.get('contract_expiry') or ''
            interval = f.get('funding_interval') or ''
            rows.append(records.ordered({
                'product_id': p.get('product_id'), 'display_name': p.get('display_name', ''),
                'root': f.get('contract_root_unit', ''), 'contract_size': records.num(f.get('contract_size')),
                'expiry': expiry, 'perpetual': expiry[:4] >= '2080' or bool(interval),
                'funding_rate': records.num(f.get('funding_rate')),
                'funding_interval_s': records.num(interval.rstrip('s')) if interval else records.num(None),
                'intraday_long_margin': records.num(im.get('long_margin_rate')),
                'intraday_short_margin': records.num(im.get('short_margin_rate')),
                'overnight_long_margin': records.num(om.get('long_margin_rate')),
                'overnight_short_margin': records.num(om.get('short_margin_rate')),
                'open_interest': records.num(f.get('open_interest')), 'price': records.num(p.get('price')),
                'volume_24h': records.num(p.get('volume_24h')),
                'quote_volume_24h': records.num(p.get('approximate_quote_24h_volume')),
                'price_increment': records.num(p.get('price_increment')),
                'base_min_size': records.num(p.get('base_min_size')),
                'session_open': bool((p.get('fcm_trading_session_details') or {}).get('is_session_open', True)),
                'trading_disabled': bool(p.get('trading_disabled') or p.get('is_disabled')),
                'cancel_only': bool(p.get('cancel_only')), 'limit_only': bool(p.get('limit_only')),
                'post_only': bool(p.get('post_only')), 'source': self.name, 'timestamp_utc': stamp}, records.FUTURE))
        return rows

    def candles(self, product_id, granularity, start, end):
        granularity = granularity.upper()
        if granularity not in records.GRANULARITY_SECONDS:
            raise ProviderError('coinbase: no %s candles' % granularity)
        step = records.GRANULARITY_SECONDS[granularity]
        t0, t1 = int(start.timestamp()), int(end.timestamp())
        bars = {}
        while t0 < t1:
            t_end = min(t0 + step * MAX_CANDLES, t1)
            data = self.get('/products/%s/candles' % product_id,
                            {'start': t0, 'end': t_end, 'granularity': granularity, 'limit': MAX_CANDLES})
            for c in data.get('candles') or []:
                s = int(c['start'])
                if int(start.timestamp()) <= s < t1:
                    bars[s] = records.ordered({
                        'product_id': product_id, 'start': records.utc_iso(s),
                        'open': records.num(c.get('open')), 'high': records.num(c.get('high')),
                        'low': records.num(c.get('low')), 'close': records.num(c.get('close')),
                        'volume': records.num(c.get('volume')), 'source': self.name}, records.CANDLE)
            t0 = t_end
        return [bars[k] for k in sorted(bars)]

    def book(self, product_id, limit=250):
        data = self.get('/product_book', {'product_id': product_id, 'limit': limit})
        pb = data.get('pricebook') or {}

        def levels(side):
            out = []
            for lvl in pb.get(side) or []:
                p, s = records.num(lvl.get('price')), records.num(lvl.get('size'))
                if p == p and s == s:
                    out.append((p, s))
            return out

        m = records.book_metrics(levels('bids'), levels('asks'))
        m.update(product_id=product_id, time=pb.get('time') or records.utc_iso(self._now()), source=self.name)
        return records.ordered(m, records.BOOK)

    def trades(self, product_id, limit=100):
        """The last `limit` public trades of a product (the ticker's trades: trade_id, price, size, side, time)."""
        data = self.get('/products/%s/ticker' % product_id, {'limit': limit})
        tr = data.get('trades') if isinstance(data, dict) else None
        return tr if isinstance(tr, list) else []

    def ticker(self, product_ids):
        rows = []
        stamp = records.utc_iso(self._now())
        for pid in product_ids:
            data = self.get('/products/%s/ticker' % pid, {'limit': 1})
            trades = data.get('trades') or []
            rows.append(records.ordered({
                'product_id': pid, 'price': records.num(trades[0].get('price')) if trades else records.num(None),
                'best_bid': records.num(data.get('best_bid')), 'best_ask': records.num(data.get('best_ask')),
                'volume_24h': records.num(None), 'source': self.name, 'timestamp_utc': stamp}, records.TICKER))
        return rows
