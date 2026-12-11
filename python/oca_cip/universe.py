# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The CIP candidate list: every Coinbase coin quoted in USD (from the snapshot), minus stablecoins and
coins too thin to day trade, ranked by a pre-screen score so the most active get the full analysis.

Pre-screen score (0-100): 24 hour dollar volume (log scale) 40, the size of the 24 hour move 40, and
24 hour volume growth 20. Every coin passing the floors is kept in the universe file and in the 24 hour
gainers list; the best settings.candidates are analyzed.
"""

from __future__ import annotations

import math

import numpy as np
import pandas as pd

from .config import import_market_data

# Wrapped and staked tokens track another coin (open_crypto broker/planner.WRAPPED): not ranked
WRAPPED = {'WBTC', 'CBBTC', 'TBTC', 'WETH', 'CBETH', 'STETH', 'WSTETH', 'RETH', 'LSETH', 'METH', 'MSOL', 'JITOSOL', 'BSOL', 'CBSOL', 'JUPSOL', 'PAXG', 'XAUT', 'WAXL', 'WCFG', 'WLUNA', 'WAMPL'}


def _log_points(value, lo: float, hi: float, points: float) -> float:
    if value is None or value != value or value <= 0:
        return 0.0
    return points * min(1.0, max(0.0, (math.log10(value) - math.log10(lo)) / (math.log10(hi) - math.log10(lo))))


def build_universe(snapshot: pd.DataFrame, settings) -> pd.DataFrame:
    """Snapshot rows that pass the floors, best pre-screen score first (column Product = product id)."""
    if snapshot is None or snapshot.empty:
        return pd.DataFrame()
    oca_market = import_market_data()
    df = snapshot.copy()
    quotes = {q.upper() for q in settings.quotes}
    df = df[df['quote'].str.upper().isin(quotes)]
    if not settings.include_stablecoins:
        df = df[~df['symbol'].map(oca_market.is_stablecoin)]
    # Wrapped and staked tokens track another coin: left out of the ranks too, as in the TAM pool and the trader
    df = df[~df['symbol'].astype(str).str.upper().isin(WRAPPED)]
    for col in ('price', 'change_24h_pct', 'quote_volume_24h', 'volume_change_24h_pct'):
        df[col] = pd.to_numeric(df[col], errors='coerce')
    # Rank by 24h dollar volume among every non-stable, non-wrapped coin of the quote currencies, before the floors:
    # the Coinbase trader trades only the top 100 (it is the pool; the CIP score still ranks the list)
    df['Volume_Rank'] = df['quote_volume_24h'].rank(ascending=False, method='first')
    df = df[(df['quote_volume_24h'] >= settings.min_quote_volume) & (df['price'] > settings.min_price)]
    if df.empty:
        return pd.DataFrame()
    change = df['change_24h_pct'] / 100
    vol_growth = (df['volume_change_24h_pct'] / 100).fillna(0)
    df['Pre_Score'] = (df['quote_volume_24h'].map(lambda v: _log_points(v, settings.min_quote_volume, 1e9, 40))
                       + change.abs().clip(upper=0.20) / 0.20 * 40
                       + vol_growth.clip(lower=0, upper=2.0) / 2.0 * 20).round(1)
    df['Product'] = df['product_id']
    df['Change'] = change
    df = df.sort_values(['Pre_Score', 'quote_volume_24h'], ascending=False).reset_index(drop=True)
    return df


GAINER_COLUMNS = ['Rank', 'Product', 'Symbol', 'Name', 'Change', 'Price', 'Quote_Volume_24h', 'RVOL', 'Session']


def gainers(rows: pd.DataFrame, change_col: str, top: int, min_change: float) -> pd.DataFrame:
    """The biggest gainers by `change_col` (a fraction), biggest first, capped at `top`."""
    if rows is None or rows.empty or change_col not in rows.columns:
        return pd.DataFrame(columns=GAINER_COLUMNS)
    change = pd.to_numeric(rows[change_col], errors='coerce')
    out = rows[change >= min_change].copy()
    if out.empty:
        return pd.DataFrame(columns=GAINER_COLUMNS)
    out['Change'] = change[change >= min_change]
    out = out.sort_values('Change', ascending=False).head(top).reset_index(drop=True)
    out.insert(0, 'Rank', range(1, len(out) + 1))
    for col in GAINER_COLUMNS:
        if col not in out.columns:
            out[col] = np.nan
    return out[GAINER_COLUMNS]


def universe_gainers(universe: pd.DataFrame, top: int, min_change: float) -> pd.DataFrame:
    """24 hour gainers from the whole screened universe (not only the analyzed coins)."""
    if universe is None or universe.empty:
        return pd.DataFrame(columns=GAINER_COLUMNS)
    u = universe.rename(columns={'symbol': 'Symbol', 'name': 'Name', 'price': 'Price',
                                 'quote_volume_24h': 'Quote_Volume_24h'})
    return gainers(u, 'Change', top, min_change)
