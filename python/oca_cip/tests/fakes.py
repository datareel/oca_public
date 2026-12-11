# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Made-up Coinbase-like data for the CIP tests (open_crypto tests/fakes.py, unchanged): no network."""

import numpy as np
import pandas as pd

from oca_cip.marketdata import Provider

END = pd.Timestamp('2026-10-21 14:30', tz='UTC')   # Wed 10:30 ET, inside the busy hours below


def hourly_candles(product, days=30, drift=0.0, vol=0.01, busy=(9, 10, 11, 12), base=100.0, seed=0,
                   end=END, pump=0.0, periods=None):
    """Hourly OHLCV with heavier volume and range in the busy US Eastern hours; `pump` adds a move over the last 4h."""
    rng = np.random.default_rng(seed)
    idx = pd.date_range(end=end.floor('h'), periods=periods or days * 24, freq='h')
    local = idx.tz_convert('America/New_York')
    is_busy = np.isin(local.hour, busy)
    rets = rng.normal(drift, vol, len(idx)) * np.where(is_busy, 2.0, 1.0)
    if pump:
        rets[-4:] += pump / 4
    close = base * np.exp(np.cumsum(rets))
    open_ = np.r_[base, close[:-1]]
    spread = np.abs(rng.normal(0, vol, len(idx))) * close * np.where(is_busy, 2.0, 1.0)
    high = np.maximum(open_, close) + spread
    low = np.minimum(open_, close) - spread
    volume = rng.uniform(800, 1200, len(idx)) * np.where(is_busy, 4.0, 1.0)
    volume[-24:] *= 3 if pump else 1
    return pd.DataFrame({'product_id': product, 'start': idx, 'open': open_, 'high': high, 'low': low,
                         'close': close, 'volume': volume, 'source': 'coinbase'})


COINS = {
    'BTC-USD': dict(base=60000, drift=0.0002, vol=0.004, seed=1),
    'ETH-USD': dict(base=3000, drift=0.0001, vol=0.006, seed=2),
    'SOL-USD': dict(base=150, drift=0.0008, vol=0.012, seed=3, pump=0.08),
    'PEPE-USD': dict(base=0.00001, drift=0.0, vol=0.02, seed=4, pump=0.15),
    'DOGE-USD': dict(base=0.12, drift=-0.0006, vol=0.01, seed=5),
}


def snapshot():
    rows = []
    for pid, kw in COINS.items():
        c = hourly_candles(pid, **kw)
        price = float(c['close'].iloc[-1])
        rows.append({'product_id': pid, 'symbol': pid.split('-')[0], 'name': pid.split('-')[0].title(),
                     'quote': 'USD', 'price': price,
                     'change_24h_pct': (price / float(c['close'].iloc[-25]) - 1) * 100,
                     'volume_24h': float(c['volume'].iloc[-24:].sum()),
                     'quote_volume_24h': kw['base'] and {'BTC-USD': 2e9, 'ETH-USD': 9e8}.get(pid, 6e7),
                     'volume_change_24h_pct': 150.0 if kw.get('pump') else 5.0, 'status': 'online',
                     'new': pid == 'PEPE-USD', 'timestamp_utc': END.strftime('%Y-%m-%dT%H:%M:%SZ'),
                     'source': 'coinbase'})
    rows += [{'product_id': 'USDC-USD', 'symbol': 'USDC', 'name': 'USD Coin', 'quote': 'USD', 'price': 1.0,
              'change_24h_pct': 0.0, 'volume_24h': 1e9, 'quote_volume_24h': 1e9, 'volume_change_24h_pct': 0,
              'status': 'online', 'new': False, 'timestamp_utc': '', 'source': 'coinbase'},
             {'product_id': 'TINY-USD', 'symbol': 'TINY', 'name': 'Tiny', 'quote': 'USD', 'price': 2.0,
              'change_24h_pct': 40.0, 'volume_24h': 10, 'quote_volume_24h': 20.0, 'volume_change_24h_pct': 0,
              'status': 'online', 'new': False, 'timestamp_utc': '', 'source': 'coinbase'}]
    return pd.DataFrame(rows).sort_values('quote_volume_24h', ascending=False).reset_index(drop=True)


class FakeMarket:
    def __init__(self, fail=(), extend_to=None):
        self.fail = set(fail)
        self.book_calls = []
        self.extend_to = extend_to      # the bars carry on after END up to this time (validation tests)

    def snapshot(self):
        return snapshot()

    def candles(self, product_id, granularity='ONE_HOUR', hours=24):
        if product_id in self.fail:
            raise RuntimeError(f'{product_id} candles: every source failed')
        kw = COINS.get(product_id, dict(seed=9))
        df = hourly_candles(product_id, days=max(1, int(hours // 24)), **kw)
        if self.extend_to is not None:     # the same history, then more bars after END
            df = hourly_candles(product_id, days=30, **kw)
            n = int((self.extend_to.floor('h') - END.floor('h')) / pd.Timedelta(hours=1))
            more = hourly_candles(product_id, **{**kw, 'base': float(df['close'].iloc[-1]), 'seed': kw['seed'] + 100,
                                                 'pump': 0.0}, end=self.extend_to, periods=n)
            df = pd.concat([df, more], ignore_index=True)
        return df

    def book(self, product_id):
        self.book_calls.append(product_id)
        thin = product_id == 'PEPE-USD'
        return {'product_id': product_id, 'spread_pct': 0.8 if thin else 0.02,
                'bid_depth_2pct_usd': 5_000 if thin else 2e6, 'ask_depth_2pct_usd': 4_000 if thin else 2e6}


class FakeProvider(Provider):
    def __init__(self, fail=(), extend_to=None):
        super().__init__(market=FakeMarket(fail, extend_to))

    def fear_greed(self):
        return {'date': '2026-10-21', 'value': 64, 'label': 'Greed'}
