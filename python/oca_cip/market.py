# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The market data layer as the CIP code calls it: the names of open_crypto's oca_market module (MarketData,
is_stablecoin, peak_hours, sessions, sentiment), built on oca_apis (providers, fallback) and oca_market (bar store,
peak hours). Tables are pandas, in open_crypto's columns, so the ported CIP code is unchanged.

  snapshot      products: Coinbase, then CoinGecko (source 'auto'), or one source
  candles       Coinbase, then Kraken, through the bar store (past OCA days cached under var/oca_market)
  book          Coinbase only (the venue the traders trade on)
"""

import datetime

import pandas as pd

from oca_apis import records
from oca_apis.providers import registry
from oca_market import bars, peak_hours, sentiment, sessions  # noqa: F401 (names the CIP code uses)

SOURCES = ('auto', 'coinbase', 'kraken', 'coingecko')
SNAPSHOT_COLUMNS = ['product_id', 'symbol', 'name', 'quote', 'price', 'change_24h_pct', 'volume_24h',
                    'quote_volume_24h', 'volume_change_24h_pct', 'status', 'new', 'timestamp_utc', 'source']
CANDLE_COLUMNS = records.CANDLE


def is_stablecoin(symbol):
    return records.is_stablecoin(symbol)


class MarketData:
    def __init__(self, source='auto', public=True, market=None, store=None, now=None):
        if source not in SOURCES:
            raise ValueError('source must be one of %s' % ', '.join(SOURCES))
        self.source = source
        self.market = market or registry.MarketData()
        self.now = now or (lambda: datetime.datetime.now(datetime.timezone.utc))
        self.store = store or bars.BarStore(self.market, now=self.now)

    def snapshot(self, quotes=('USD',), top=None):
        order = None if self.source == 'auto' else [self.source]
        rows = []
        for q in quotes:
            got = self.market.products(q, order=order)
            self.store.save_products(got)      # the Market DB's product facts (oca_prod imports them)
            rows.extend(got)
        df = pd.DataFrame(rows)
        if df.empty:
            return pd.DataFrame(columns=SNAPSHOT_COLUMNS)
        # open_crypto's snapshot left out products that cannot trade now (disabled or not online)
        tradable = ~df['trading_disabled'].fillna(False).astype(bool) & df['status'].fillna('').isin(['online', ''])
        df = df[tradable]
        df = df[SNAPSHOT_COLUMNS].sort_values('quote_volume_24h', ascending=False, na_position='last')
        df = df.reset_index(drop=True)
        return df.head(top) if top else df

    def candles(self, product_id, granularity='ONE_HOUR', hours=24):
        end = self.now()
        start = end - datetime.timedelta(hours=hours)
        if granularity.upper() == 'ONE_DAY':
            # daily bars (TAM / FAM, years of them) go straight to the providers: oca_hold keeps its own cache
            rows = self.market.candles(product_id, granularity, start, end)
        else:
            rows = self.store.candles(product_id, granularity, start, end)
        if not rows:
            raise RuntimeError('%s candles: no data' % product_id)
        df = pd.DataFrame(rows, columns=CANDLE_COLUMNS)
        df['start'] = pd.to_datetime(df['start'], utc=True)
        return df

    def book(self, product_id, limit=250):
        return self.market.book(product_id, limit, order=['coinbase'])

    def coin_info(self, top=250):
        """CoinGecko market cap, supply and ATH per symbol (open_crypto's coingecko.markets table)."""
        from oca_apis.providers.coingecko import MARKET
        provider = self.market.provider('coingecko')
        df = pd.DataFrame(provider.markets(top=top), columns=MARKET)
        return df
