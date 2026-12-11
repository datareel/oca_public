# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Market data for the swing (TAM) and long hold (FAM) plans.

Daily bars are Coinbase ONE_DAY candles (Kraken as the backup), which are UTC days: a daily bar closes at
00:00 UTC, 20:00 ET in summer and 19:00 ET in winter, and a weekly bar closes with Sunday's daily bar
(Sunday 20:00 / 19:00 ET). Every time on the pages is US Eastern.

Years of daily bars for a hundred coins is a lot of requests, so they are cached on disk under
proc/crypto_market_data/daily/<product>.csv: a run fetches only the last few days and merges them in.
"""

from __future__ import annotations

import logging
from pathlib import Path

import pandas as pd

from oca_cip.marketdata import MARKET_TZ, DataError
from oca_cip.storage import atomic_write_text

log = logging.getLogger('oca_hold.data')

OHLCV = ['Open', 'High', 'Low', 'Close', 'Volume']
CACHE_COLUMNS = ['start', 'open', 'high', 'low', 'close', 'volume', 'source']
REFRESH_DAYS = 4          # days fetched again on every run (the open bar and late corrections)
CACHE_DAYS = 2200         # about 6 years kept per coin


def et(ts) -> pd.Timestamp:
    """Any time as a US Eastern timestamp (a naive time is taken as Eastern)."""
    ts = pd.Timestamp(ts)
    # a naive time in the repeated 01:00 hour of the fall-back night is taken as the first (daylight) one
    return (ts.tz_localize(MARKET_TZ, ambiguous=True, nonexistent='shift_forward') if ts.tzinfo is None
            else ts.tz_convert(MARKET_TZ))


def floor_hour(ts) -> pd.Timestamp:
    """The start of the hour of `ts` in US Eastern. Floored in UTC: on the night clocks fall back, 01:00 ET happens
    twice and an Eastern floor raises 'Cannot infer dst time' (OCA TAM failed every run from 2026-11-01)."""
    return et(ts).tz_convert('UTC').floor('h').tz_convert(MARKET_TZ)


def close_time(bar_start) -> pd.Timestamp:
    """The US Eastern time a UTC daily bar closes: its start + 1 day."""
    start = pd.Timestamp(bar_start)
    start = start.tz_localize('UTC') if start.tzinfo is None else start
    return (start + pd.Timedelta(days=1)).tz_convert(MARKET_TZ)


def next_close(now, days_ahead: int = 0) -> pd.Timestamp:
    """The daily close (00:00 UTC) at or after `now`, plus days_ahead days, in US Eastern time."""
    utc = et(now).tz_convert('UTC')
    first = utc.normalize() + pd.Timedelta(days=1) if utc != utc.normalize() else utc
    return (first + pd.Timedelta(days=days_ahead)).tz_convert(MARKET_TZ)


def to_bars(candles: pd.DataFrame) -> pd.DataFrame:
    """oca_market candles -> Open/High/Low/Close/Volume indexed by the UTC bar start."""
    if candles is None or candles.empty:
        return pd.DataFrame(columns=OHLCV, index=pd.DatetimeIndex([], tz='UTC', name='Start'))
    df = candles.rename(columns={'open': 'Open', 'high': 'High', 'low': 'Low', 'close': 'Close', 'volume': 'Volume'})
    idx = pd.DatetimeIndex(pd.to_datetime(df['start'], utc=True), name='Start')
    df = df.set_index(idx)[OHLCV].astype(float)
    return df[~df.index.duplicated(keep='last')].sort_index()


def weekly_bars(daily: pd.DataFrame) -> pd.DataFrame:
    """
    Closed UTC daily bars rolled up into Monday-Sunday weeks, labelled by the start of the week's Sunday bar,
    so close_time(label) is when the week closed (Sunday evening ET). A week still forming is left out.
    """
    if daily.empty:
        return daily
    w = daily.resample('W-SUN').agg(
        {'Open': 'first', 'High': 'max', 'Low': 'min', 'Close': 'last', 'Volume': 'sum'}).dropna(subset=['Open'])
    return w[w.index <= daily.index[-1]]


class HoldData:
    """
    What the TAM / FAM runs read. `provider` is an oca_cip.marketdata.Provider (tests pass one built on a
    fake market). `cache_dir` None turns the daily cache off.
    """

    def __init__(self, provider, cache_dir: Path | None, now):
        self.provider = provider
        self.market = provider.market
        self.cache_dir = cache_dir
        self.now = et(now)
        self._daily: dict = {}

    def snapshot(self) -> pd.DataFrame:
        return self.provider.snapshot()

    def coin_info(self, top: int = 250) -> pd.DataFrame:
        return self.market.coin_info(top=top)

    def fear_greed(self):
        try:
            return self.provider.fear_greed()
        except Exception as error:   # sentiment is context only
            log.warning("Fear & Greed unavailable: %s", error)
            return None

    # -------------------------------------------------------------- daily bars
    def _cache_path(self, product: str) -> Path | None:
        return None if self.cache_dir is None else self.cache_dir / f"{product}.csv"

    def _read_cache(self, product: str) -> pd.DataFrame:
        path = self._cache_path(product)
        if path is None or not path.is_file():
            return pd.DataFrame(columns=CACHE_COLUMNS)
        try:
            df = pd.read_csv(path, float_precision='round_trip')
            df['start'] = pd.to_datetime(df['start'], utc=True)
            return df
        except (OSError, ValueError, KeyError) as error:
            log.warning("%s: unreadable daily cache %s (%s), fetching again", product, path, error)
            return pd.DataFrame(columns=CACHE_COLUMNS)

    def _fetch(self, product: str, days: float) -> pd.DataFrame:
        try:
            return self.market.candles(product, granularity='ONE_DAY', hours=int(days * 24) + 24)
        except RuntimeError as error:   # every source failed for this coin
            raise DataError(str(error)) from error

    def daily(self, product: str, days: int) -> tuple[pd.DataFrame, float]:
        """
        (closed daily bars, the latest price). The bar still forming is left out of the bars; its close
        is the latest price. Raises DataError when no source has bars for the coin.
        """
        key = (product, days)
        if key in self._daily:
            return self._daily[key]
        cached = self._read_cache(product)
        now_utc = self.now.tz_convert('UTC')
        if len(cached):
            first, last = cached['start'].min(), cached['start'].max()
            fresh = (now_utc - last) <= pd.Timedelta(days=30)
            covers = first <= now_utc - pd.Timedelta(days=days) or len(cached) >= CACHE_DAYS - 5
        else:
            fresh = covers = False
        if fresh and covers:
            new = self._fetch(product, (now_utc - cached['start'].max()) / pd.Timedelta(days=1) + REFRESH_DAYS)
        else:
            new = self._fetch(product, days)
        source = str(new['source'].iloc[0]) if 'source' in new and len(new) else ''
        merged = pd.concat([cached, new[[c for c in CACHE_COLUMNS if c in new.columns]]], ignore_index=True)
        merged['start'] = pd.to_datetime(merged['start'], utc=True)
        merged = merged.drop_duplicates('start', keep='last').sort_values('start').tail(CACHE_DAYS)
        path = self._cache_path(product)
        if path is not None and len(new):
            out = merged.copy()
            out['start'] = out['start'].dt.strftime('%Y-%m-%dT%H:%M:%SZ')
            atomic_write_text(path, out.to_csv(index=False, lineterminator='\n'))
        bars = to_bars(merged)
        bars = bars[bars.index >= now_utc - pd.Timedelta(days=days)]
        if bars.empty:
            raise DataError("no daily bars")
        forming = bars.index[-1] + pd.Timedelta(days=1) > now_utc
        price = float(bars['Close'].iloc[-1])
        closed = bars.iloc[:-1] if forming else bars
        closed.attrs['source'] = source or 'cache'
        self._daily[key] = (closed, price)
        return closed, price

    # -------------------------------------------------------------- hourly bars
    def hourly_since(self, product: str, since, max_days: int = 30) -> pd.DataFrame:
        """Hourly bars (US Eastern index) that start at or after the hour of `since`, up to now."""
        since = floor_hour(since)
        hours = min(max_days * 24, max(1, int((self.now - since) / pd.Timedelta(hours=1)) + 2))
        try:
            candles = self.market.candles(product, granularity='ONE_HOUR', hours=hours)
        except RuntimeError as error:
            raise DataError(str(error)) from error
        bars = to_bars(candles)
        if bars.empty:
            return bars
        bars.index = bars.index.tz_convert(MARKET_TZ).rename('Time')
        return bars[(bars.index >= since) & (bars.index <= self.now)]
