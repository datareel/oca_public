# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
CoinGecko: market cap, supply, all-time high and categories (what Coinbase does not publish), and the products
backup when Coinbase is down. Data only. An optional free demo key (keys.load_token('coingecko')) raises the
rate limit; it goes in a header, never in the URL.
"""

import datetime

from .. import http, keys, records
from .base import NotProvided, Provider

BASE_URL = 'https://api.coingecko.com/api/v3'
RATE_PER_SECOND = 0.4   # the free tier allows about 30 a minute; stay well under
MARKET = ['symbol', 'coingecko_id', 'name', 'price', 'market_cap', 'market_cap_rank', 'fdv', 'total_volume',
          'circulating_supply', 'total_supply', 'max_supply', 'ath', 'ath_change_pct', 'ath_date',
          'atl', 'change_1h_pct', 'change_24h_pct', 'change_7d_pct', 'change_30d_pct', 'last_updated']


class CoinGecko(Provider):
    name = 'coingecko'

    def __init__(self, get=None, now=None, key=None, settings=None):
        self._get = get or http.get_json
        self._now = now or (lambda: datetime.datetime.now(datetime.timezone.utc))
        self._key = key if key is not None else (keys.load_token('coingecko') or '')
        self._rate = http.budget('api.coingecko.com', RATE_PER_SECOND, burst=2)

    def get(self, path, params=None):
        headers = {'x-cg-demo-api-key': self._key} if self._key else {}
        if self._get is http.get_json:
            return http.get_json(BASE_URL + path, params, headers=headers, rate=self._rate)
        return self._get(BASE_URL + path, params, headers=headers)

    def markets(self, top=250):
        """MARKET rows, the top coins by market cap; a repeated symbol keeps the biggest market cap."""
        rows, page, per_page = [], 1, min(250, top)
        while len(rows) < top:
            data = self.get('/coins/markets', {'vs_currency': 'usd', 'order': 'market_cap_desc',
                                               'per_page': per_page, 'page': page,
                                               'price_change_percentage': '1h,24h,7d,30d'})
            if not data:
                break
            for c in data:
                rows.append(records.ordered({
                    'symbol': (c.get('symbol') or '').upper(), 'coingecko_id': c.get('id'), 'name': c.get('name'),
                    'price': records.num(c.get('current_price')), 'market_cap': records.num(c.get('market_cap')),
                    'market_cap_rank': c.get('market_cap_rank'),
                    'fdv': records.num(c.get('fully_diluted_valuation')),
                    'total_volume': records.num(c.get('total_volume')),
                    'circulating_supply': records.num(c.get('circulating_supply')),
                    'total_supply': records.num(c.get('total_supply')),
                    'max_supply': records.num(c.get('max_supply')), 'ath': records.num(c.get('ath')),
                    'ath_change_pct': records.num(c.get('ath_change_percentage')), 'ath_date': c.get('ath_date'),
                    'atl': records.num(c.get('atl')),
                    'change_1h_pct': records.num(c.get('price_change_percentage_1h_in_currency')),
                    'change_24h_pct': records.num(c.get('price_change_percentage_24h_in_currency',
                                                        c.get('price_change_percentage_24h'))),
                    'change_7d_pct': records.num(c.get('price_change_percentage_7d_in_currency')),
                    'change_30d_pct': records.num(c.get('price_change_percentage_30d_in_currency')),
                    'last_updated': c.get('last_updated')}, MARKET))
            if len(data) < per_page:
                break
            page += 1
        seen, out = set(), []
        for r in sorted(rows[:top], key=lambda r: -(r['market_cap'] if r['market_cap'] == r['market_cap'] else -1)):
            if r['symbol'] not in seen:
                seen.add(r['symbol'])
                out.append(r)
        return out

    def products(self, quote='USD'):
        """The markets in the PRODUCT layout (the backup universe); no status flags or increments."""
        stamp = records.utc_iso(self._now())
        out = []
        for m in self.markets():
            price = m['price']
            out.append(records.ordered({
                'product_id': '%s-%s' % (m['symbol'], quote.upper()), 'symbol': m['symbol'], 'name': m['name'],
                'quote': quote.upper(), 'price': price, 'change_24h_pct': m['change_24h_pct'],
                'volume_24h': m['total_volume'] / price if price else records.num(None),
                'quote_volume_24h': m['total_volume'],
                'volume_change_24h_pct': records.num(None), 'status': 'online', 'trading_disabled': False,
                'cancel_only': False, 'limit_only': False, 'post_only': False, 'new': False,
                'base_increment': records.num(None), 'quote_increment': records.num(None),
                'base_min_size': records.num(None), 'source': self.name, 'timestamp_utc': stamp},
                records.PRODUCT))
        out.sort(key=lambda r: -(r['quote_volume_24h'] if r['quote_volume_24h'] == r['quote_volume_24h'] else -1))
        return out

    def candles(self, product_id, granularity, start, end):
        raise NotProvided('coingecko: candles (Kraken is the candles backup)')
