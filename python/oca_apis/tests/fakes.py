# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Made-up API replies in the vendors' shapes (no recorded vendor data), and a URL-routing fake getter."""

import datetime

from oca_apis import http

UTC = datetime.timezone.utc
NOW = datetime.datetime(2026, 11, 18, 17, 0, tzinfo=UTC)


class FakeGet:
    def __init__(self, routes):
        self.routes, self.calls = routes, []

    def __call__(self, url, params=None, headers=None):
        self.calls.append((url, dict(params or {}), dict(headers or {})))
        for key, value in self.routes.items():
            if key in url:
                if isinstance(value, Exception):
                    raise value
                return value(params) if callable(value) else value
        raise http.HttpError('test', 'network', 'no route')


CB_PRODUCTS = {'products': [
    {'product_id': 'ETH-USD', 'base_display_symbol': 'ETH', 'base_name': 'Ethereum', 'quote_currency_id': 'USD',
     'price': '3000', 'price_percentage_change_24h': '2.5', 'volume_24h': '1000', 'status': 'online',
     'base_increment': '0.00000001', 'quote_increment': '0.01', 'base_min_size': '0.00000001'},
    {'product_id': 'BTC-USD', 'base_display_symbol': 'BTC', 'base_name': 'Bitcoin', 'quote_currency_id': 'USD',
     'price': '90000', 'price_percentage_change_24h': '-1', 'volume_24h': '500',
     'approximate_quote_24h_volume': '45000000', 'status': 'online', 'limit_only': True,
     'base_increment': '0.00000001', 'quote_increment': '0.01', 'base_min_size': '0.00000001'},
    {'product_id': 'BTC-EUR', 'quote_currency_id': 'EUR', 'price': '80000', 'volume_24h': '1'},
]}


def cb_candles(params):
    """Coinbase answers newest first; one bar per granularity step in [start, end)."""
    step = {'ONE_HOUR': 3600, 'FIVE_MINUTE': 300}[params['granularity']]
    t = int(params['start'])
    bars = []
    while t < int(params['end']):
        bars.append({'start': str(t), 'low': '1', 'high': '3', 'open': '2', 'close': '2.5', 'volume': '7'})
        t += step
    return {'candles': list(reversed(bars))}


CB_BOOK = {'pricebook': {'product_id': 'BTC-USD', 'time': '2026-11-18T17:00:00Z',
                         'bids': [{'price': '99', 'size': '10'}, {'price': '98.5', 'size': '100'},
                                  {'price': '90', 'size': '1000'}],
                         'asks': [{'price': '101', 'size': '10'}, {'price': '102', 'size': '5'}]}}
CB_TICKER = {'trades': [{'price': '100.5'}], 'best_bid': '100', 'best_ask': '101'}


def kraken_ohlc(params):
    since = int(params['since']) + 1
    step = int(params['interval']) * 60
    bars = [[t, '1', '2', '0.5', '1.5', '1.2', '10', 3] for t in range(since - step, since + step * 8, step)]
    return {'error': [], 'result': {'XXBTZUSD': bars, 'last': since}}


CG_MARKETS = [
    {'id': 'bitcoin', 'symbol': 'btc', 'name': 'Bitcoin', 'current_price': 90000, 'market_cap': 1.8e12,
     'total_volume': 3e10, 'price_change_percentage_24h_in_currency': 1.0},
    {'id': 'fake-btc', 'symbol': 'btc', 'name': 'Copycat', 'current_price': 1, 'market_cap': 10, 'total_volume': 5},
    {'id': 'ethereum', 'symbol': 'eth', 'name': 'Ethereum', 'current_price': 3000, 'market_cap': 3.6e11,
     'total_volume': 4e10},
]
