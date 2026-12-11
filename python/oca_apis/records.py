# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The record layouts every provider returns, as plain dicts with a fixed key order (the column order of the CSV
and JSONL files OCA writes, shared with oca_prod for byte parity). Times are UTC ISO 8601 with a Z.

  PRODUCT   one tradable coin: product_id 'BTC-USD', symbol, quote, price, 24 h change and volume, status
  CANDLE    one OHLCV bar: product_id, start (bar start, UTC), open, high, low, close, volume (base units)
  BOOK      one order book summary: best bid / ask, mid, spread %, USD depth within 0.5% and 2% of the mid
  TICKER    one last-price row
"""

import datetime
import math

PRODUCT = ['product_id', 'symbol', 'name', 'quote', 'price', 'change_24h_pct', 'volume_24h', 'quote_volume_24h',
           'volume_change_24h_pct', 'status', 'trading_disabled', 'cancel_only', 'limit_only', 'post_only', 'new',
           'base_increment', 'quote_increment', 'base_min_size', 'source', 'timestamp_utc']
CANDLE = ['product_id', 'start', 'open', 'high', 'low', 'close', 'volume', 'source']
BOOK = ['product_id', 'time', 'best_bid', 'best_ask', 'mid', 'spread_pct',
        'bid_depth_0.5pct_usd', 'ask_depth_0.5pct_usd', 'bid_depth_2pct_usd', 'ask_depth_2pct_usd', 'source']
FUTURE = ['product_id', 'display_name', 'root', 'contract_size', 'expiry', 'perpetual', 'funding_rate',
          'funding_interval_s', 'intraday_long_margin', 'intraday_short_margin', 'overnight_long_margin',
          'overnight_short_margin', 'open_interest', 'price', 'volume_24h', 'quote_volume_24h', 'price_increment',
          'base_min_size', 'session_open', 'trading_disabled', 'cancel_only', 'limit_only', 'post_only', 'source',
          'timestamp_utc']
TICKER = ['product_id', 'price', 'best_bid', 'best_ask', 'volume_24h', 'source', 'timestamp_utc']

GRANULARITY_SECONDS = {
    'ONE_MINUTE': 60, 'FIVE_MINUTE': 300, 'FIFTEEN_MINUTE': 900, 'THIRTY_MINUTE': 1800,
    'ONE_HOUR': 3600, 'TWO_HOUR': 7200, 'SIX_HOUR': 21600, 'ONE_DAY': 86400,
}

# Dollar-pegged coins: no trend to trade (open_crypto provider.STABLECOINS)
STABLECOINS = frozenset({'USDT', 'USDC', 'DAI', 'PYUSD', 'USDS', 'FDUSD', 'TUSD', 'GUSD', 'USDP', 'EURC', 'PAX',
                         'RLUSD', 'USD1', 'USDE', 'FRAX', 'LUSD', 'BUSD', 'GYEN', 'EUROC'})


def is_stablecoin(product_id):
    return (product_id or '').split('-')[0].upper() in STABLECOINS


def num(value):
    try:
        f = float(value)
    except (TypeError, ValueError):
        return math.nan
    return f


def utc_iso(when):
    """datetime or epoch seconds -> '2026-11-18T12:00:00Z'."""
    if isinstance(when, (int, float)):
        when = datetime.datetime.fromtimestamp(when, datetime.timezone.utc)
    if when.tzinfo is None:
        when = when.replace(tzinfo=datetime.timezone.utc)
    return when.astimezone(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')


def ordered(row, layout):
    """The row with exactly the layout's keys, in order (missing keys = None)."""
    return {k: row.get(k) for k in layout}


def book_metrics(bids, asks, depth_pct=(0.5, 2.0)):
    """Best bid / ask, mid, spread % and the USD resting within each depth % of the mid ([(price, size)] in)."""
    bids = sorted(bids, key=lambda x: -x[0])
    asks = sorted(asks, key=lambda x: x[0])
    out = {'best_bid': math.nan, 'best_ask': math.nan, 'mid': math.nan, 'spread_pct': math.nan}
    for pct in depth_pct:
        out['bid_depth_%gpct_usd' % pct] = 0.0
        out['ask_depth_%gpct_usd' % pct] = 0.0
    if not bids or not asks:
        return out
    bid, ask = bids[0][0], asks[0][0]
    mid = (bid + ask) / 2
    out.update(best_bid=bid, best_ask=ask, mid=mid, spread_pct=(ask - bid) / mid * 100)
    for pct in depth_pct:
        lo, hi = mid * (1 - pct / 100), mid * (1 + pct / 100)
        out['bid_depth_%gpct_usd' % pct] = sum(p * s for p, s in bids if p >= lo)
        out['ask_depth_%gpct_usd' % pct] = sum(p * s for p, s in asks if p <= hi)
    return out
