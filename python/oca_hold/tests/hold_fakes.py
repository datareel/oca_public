# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Synthetic daily and hourly Coinbase-like bars for the TAM / FAM tests: no network."""

import os
import sys

import numpy as np
import pandas as pd


from oca_cip.marketdata import Provider

NOW = pd.Timestamp('2026-10-23 14:00', tz='America/New_York')
DAYS = 1600

# drift and volatility per day; `shape` bends the path: 'pullback' ends with a dip to the 21 day EMA in an
# uptrend, 'down' falls, 'hot' runs straight up at the end
COINS = {
    'BTC-USD': dict(base=20000, drift=0.0012, vol=0.02, seed=1),
    'ETH-USD': dict(base=1000, drift=0.0010, vol=0.025, seed=2),
    'SOL-USD': dict(base=10, drift=0.0025, vol=0.03, seed=3, shape='pullback'),
    'LINK-USD': dict(base=5, drift=0.0018, vol=0.03, seed=4, shape='pullback'),
    'DOGE-USD': dict(base=0.3, drift=-0.0012, vol=0.03, seed=5, shape='down'),
    'PEPE-USD': dict(base=0.000001, drift=0.002, vol=0.05, seed=6, shape='hot'),
    'AVAX-USD': dict(base=20, drift=0.0015, vol=0.03, seed=7, shape='pullback'),
    'NEW-USD': dict(base=1, drift=0.0, vol=0.03, seed=8, days=60),
}


def daily_series(product, end=NOW):
    kw = COINS.get(product, dict(base=1.0, drift=0.0, vol=0.02, seed=99))
    rng = np.random.default_rng(kw['seed'])
    n = kw.get('days', DAYS)
    rets = rng.normal(kw['drift'], kw['vol'], n)
    shape = kw.get('shape')
    if shape == 'pullback':
        rets[-60:-8] = abs(rets[-60:-8]) * 0.6 + 0.004       # a strong run ...
        rets[-8:] = -0.006                                    # ... then a short dip toward the EMA
    elif shape == 'down':
        rets[-200:] = -abs(rets[-200:]) * 0.5 - 0.002
    elif shape == 'hot':
        rets[-15:] = 0.06
    close = kw['base'] * np.exp(np.cumsum(rets))
    open_ = np.r_[kw['base'], close[:-1]]
    wick = np.abs(rng.normal(0, kw['vol'] / 2, n)) * close
    start = end.tz_convert('UTC').normalize() - pd.Timedelta(days=n - 1)      # the last bar is today's (forming)
    idx = pd.date_range(start, periods=n, freq='D')
    vol = rng.uniform(1e6, 2e6, n) / close
    if shape == 'pullback':
        vol[-25:] *= 1.6
    return pd.DataFrame({'product_id': product, 'start': idx, 'open': open_, 'high': np.maximum(open_, close) + wick,
                         'low': np.minimum(open_, close) - wick, 'close': close, 'volume': vol})


class HoldMarket:
    """oca_market.MarketData stand-in. hourly: {product: DataFrame of hourly candles} overrides the default
    flat hours at the last price. calls: the candle requests made."""

    def __init__(self, now=NOW, fail=(), hourly=None, info=None, coins=None):
        self.now = now
        self.fail = set(fail)
        self.hourly = hourly or {}
        self.info = info
        self.coins = coins or list(COINS)
        self.calls = []

    def snapshot(self):
        rows = []
        for i, pid in enumerate(self.coins + ['USDC-USD', 'WBTC-USD']):
            d = daily_series(pid, self.now)
            price = float(d['close'].iloc[-1])
            rows.append({'product_id': pid, 'symbol': pid.split('-')[0], 'name': pid.split('-')[0].title(),
                         'quote': 'USD', 'price': price, 'change_24h_pct': 1.0, 'volume_24h': 1e6,
                         'quote_volume_24h': 1e9 / (i + 1), 'volume_change_24h_pct': 0.0, 'status': 'online',
                         'new': False, 'timestamp_utc': '', 'source': 'coinbase'})
        return pd.DataFrame(rows)

    def coin_info(self, top=250):
        if self.info is None:
            raise RuntimeError('CoinGecko unavailable')
        return self.info

    def candles(self, product_id, granularity='ONE_HOUR', hours=24):
        self.calls.append((product_id, granularity, hours))
        if product_id in self.fail:
            raise RuntimeError(f'{product_id} candles: every source failed')
        if granularity == 'ONE_DAY':
            d = daily_series(product_id, self.now)
            first = self.now.tz_convert('UTC') - pd.Timedelta(hours=hours)
            return d[d['start'] + pd.Timedelta(days=1) > first].assign(source='coinbase').reset_index(drop=True)
        if product_id in self.hourly:
            h = self.hourly[product_id]
            first = self.now.tz_convert('UTC') - pd.Timedelta(hours=hours)
            return h[(h['start'] >= first.floor('h')) & (h['start'] <= self.now.tz_convert('UTC'))].assign(
                source='coinbase')
        last = float(daily_series(product_id, self.now)['close'].iloc[-1])
        idx = pd.date_range(end=self.now.tz_convert('UTC').floor('h'), periods=min(hours, 24 * 30), freq='h')
        return pd.DataFrame({'product_id': product_id, 'start': idx, 'open': last, 'high': last * 1.001,
                             'low': last * 0.999, 'close': last, 'volume': 1.0, 'source': 'coinbase'})


class HoldProvider(Provider):
    def __init__(self, **kw):
        super().__init__(market=HoldMarket(**kw))

    def fear_greed(self):
        return {'date': '2026-10-23', 'value': 64, 'label': 'Greed'}


def hourly_path(product, start, prices):
    """Hourly candles from `start` (Eastern) through `prices` (each bar opens at the last close)."""
    idx = pd.date_range(pd.Timestamp(start).tz_convert('UTC').floor('h'), periods=len(prices), freq='h')
    opens = np.r_[prices[0], prices[:-1]]
    return pd.DataFrame({'product_id': product, 'start': idx, 'open': opens,
                         'high': np.maximum(opens, prices) * 1.001, 'low': np.minimum(opens, prices) * 0.999,
                         'close': prices, 'volume': 1.0})
