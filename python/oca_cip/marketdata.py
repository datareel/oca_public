# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Glue between the OCA market data layer (oca_cip.market: oca_apis + oca_market) and the CIP model: candles
come back as OHLCV frames indexed by US Eastern time with the column names the indicators expect.
"""

from __future__ import annotations

import pandas as pd

from .config import import_market_data

MARKET_TZ = 'America/New_York'


class DataError(RuntimeError):
    """No usable data for one coin; the run skips it and carries on."""


def to_ohlcv(candles: pd.DataFrame, tz: str = MARKET_TZ) -> pd.DataFrame:
    """oca_market candles (start, open, high, low, close, volume) -> Open/High/Low/Close/Volume by local time."""
    if candles is None or candles.empty:
        return pd.DataFrame(columns=['Open', 'High', 'Low', 'Close', 'Volume'])
    df = candles.rename(columns={'open': 'Open', 'high': 'High', 'low': 'Low', 'close': 'Close', 'volume': 'Volume'})
    idx = pd.to_datetime(df['start'], utc=True).dt.tz_convert(tz)
    df = df.set_index(pd.DatetimeIndex(idx, name='Time'))[['Open', 'High', 'Low', 'Close', 'Volume']].astype(float)
    return df[~df.index.duplicated(keep='last')].sort_index()


def daily_bars(hourly: pd.DataFrame) -> pd.DataFrame:
    """Hourly bars rolled up into US Eastern calendar days (the OCA trading day)."""
    if hourly.empty:
        return hourly
    d = hourly.groupby(hourly.index.date).agg(
        Open=('Open', 'first'), High=('High', 'max'), Low=('Low', 'min'), Close=('Close', 'last'),
        Volume=('Volume', 'sum'), Bars=('Close', 'size'))
    d.index = pd.DatetimeIndex(pd.to_datetime(d.index)).tz_localize(hourly.index.tz)
    return d


class Provider:
    """
    What the CIP run needs from the market data layer. `source` picks the universe (snapshot) source:
    auto (Coinbase, then CoinGecko), coinbase or coingecko. Candles always try Coinbase, then Kraken.
    Tests pass `market` (a fake with the same methods).
    """

    def __init__(self, source: str = 'auto', public: bool = False, market=None):
        if market is None:
            oca_market = import_market_data()
            market = oca_market.MarketData(source='auto', public=public)
            self._universe = (market if source == 'auto'
                              else oca_market.MarketData(source=source, public=public, market=market.market,
                                                         store=market.store))
        else:
            self._universe = market
        self.market = market

    def snapshot(self) -> pd.DataFrame:
        return self._universe.snapshot()

    def hourly(self, product_id: str, days: int) -> pd.DataFrame:
        try:
            candles = self.market.candles(product_id, granularity='ONE_HOUR', hours=days * 24)
        except RuntimeError as error:   # every source failed for this coin
            raise DataError(str(error)) from error
        df = to_ohlcv(candles)
        df.attrs['source'] = str(candles['source'].iloc[0]) if 'source' in candles and len(candles) else ''
        return df

    def intraday(self, product_id: str, day, now, granularity: str = 'FIVE_MINUTE') -> pd.DataFrame:
        """The bars of one past US Eastern day (validation), fetched back from `now`. 5 minute bars by
        default; Kraken keeps only about 60 hours of them, so an older day may come back short."""
        start = pd.Timestamp(day).tz_localize(MARKET_TZ)
        now = pd.Timestamp(now)
        now = now.tz_localize(MARKET_TZ) if now.tzinfo is None else now.tz_convert(MARKET_TZ)
        hours = max(1, int((now - start) / pd.Timedelta(hours=1)) + 1)
        try:
            candles = self.market.candles(product_id, granularity=granularity, hours=hours)
        except RuntimeError as error:
            raise DataError(str(error)) from error
        df = to_ohlcv(candles)
        df = df[df.index.normalize() == start]
        df.attrs['granularity'] = granularity
        return df

    def book(self, product_id: str) -> dict:
        return self.market.book(product_id)

    def fear_greed(self):
        oca_market = import_market_data()
        df = oca_market.sentiment.fear_greed(days=1)
        return None if df.empty else df.iloc[0].to_dict()
