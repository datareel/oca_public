# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Trend reads -> how to buy (entry mode) and how to sell (exit mode). Pure functions, no I/O.

The OSA SIP trader's strategy on crypto. Inputs are a day trade row (cip_daytrade_top10.csv) refreshed
every cycle with reads() of the coin's latest 5 minute bars.

Entry modes
  bottom    5 minute downtrend likely to continue: buy nothing while it falls; once the price is at the
            add price and the bars show a higher low, buy the full size there in one order
  scale_in  downtrend bottoming out, or Entry_Style 'Scale in': thirds at Buy_Start, Add_Price and a
            flush level halfway from Add_Price to Stop_Exit
  full      no downtrend and Entry_Style 'Full size': one buy at Buy_Start

Exit modes (each exit is a bracket: a limit sell at the target with a stop under it, one cancels the other)
  ladder    strong upside: a quarter at each of Sell_Target_1..4 (the CIP plan)
  split     more upside: half at Sell_Target_1, half at Sell_Target_2
  target1   weak: everything at Sell_Target_1
A trade whose 5 minute trend turns bearish loses its higher targets (lowered to Target 1 or the price).
"""

from __future__ import annotations

import math

import pandas as pd

BOTTOM, SCALE_IN, FULL = 'bottom', 'scale_in', 'full'
LADDER, SPLIT, TARGET1 = 'ladder', 'split', 'target1'
EXIT_RANK = {TARGET1: 0, SPLIT: 1, LADDER: 2}
TARGETS = {LADDER: 4, SPLIT: 2, TARGET1: 1}


def num(value):
    """A float, or None for missing / NaN / text."""
    try:
        f = float(value)
    except (TypeError, ValueError):
        return None
    return None if math.isnan(f) else f


def truthy(value) -> bool:
    """CSV booleans come back as True/False, 'True'/'False' or NaN."""
    if isinstance(value, str):
        return value.strip().lower() in ('true', '1', 'yes')
    return bool(num(value))


def px(value) -> float | None:
    """A price rounded to 6 significant figures (as the CIP plan): BTC 67123.4, PEPE 0.0000123456."""
    v = num(value)
    return None if v is None else float(f"{v:.6g}")


def reads(bars: pd.DataFrame) -> dict:
    """The live reads of the latest 5 minute bars: last price, 5 minute trend (EMA 9 / 21) and higher low."""
    if bars is None or len(bars) == 0:
        return {}
    close = bars['Close'].astype(float)
    out = {'Intraday_Last': float(close.iloc[-1]), 'Intraday_Trend': 'Neutral', 'Higher_Low': higher_low(bars)}
    if len(close) >= 21:
        e9 = float(close.ewm(span=9, adjust=False).mean().iloc[-1])
        e21 = float(close.ewm(span=21, adjust=False).mean().iloc[-1])
        last = out['Intraday_Last']
        if last > e21 and e9 > e21:
            out['Intraday_Trend'] = 'Bullish'
        elif last < e21 and e9 < e21:
            out['Intraday_Trend'] = 'Bearish'
    return out


def higher_low(bars: pd.DataFrame) -> bool:
    """The last 5 minute bar's low is above the lowest low of the two bars before it."""
    if bars is None or len(bars) < 3:
        return False
    lows = bars['Low'].to_numpy()
    return bool(lows[-1] > min(lows[-3], lows[-2]))


def downtrend(row: dict) -> str:
    """'strong' (likely to continue), 'bottoming' or 'none'."""
    if row.get('Intraday_Trend') == 'Bearish':
        return 'bottoming' if truthy(row.get('Higher_Low')) else 'strong'
    if row.get('Daily_Trend') == 'Bearish' and row.get('Collapse_Risk') == 'High':
        return 'strong'
    return 'none'


def entry_mode(row: dict) -> str:
    trend = downtrend(row)
    if trend == 'strong':
        return BOTTOM
    if trend == 'bottoming':
        return SCALE_IN
    return FULL if row.get('Entry_Style') == 'Full size' else SCALE_IN


def bottom_confirmed(row: dict) -> bool:
    """For the bottom entry mode: price is at or under the add price, above the stop, and turning up."""
    last, add, stop = num(row.get('Intraday_Last')), num(row.get('Add_Price')), num(row.get('Stop_Exit'))
    if last is None or add is None or stop is None:
        return False
    return stop < last <= add and truthy(row.get('Higher_Low'))


def exit_mode(row: dict, split_rr: float = 1.5, ladder_rr: float = 2.0) -> str:
    """Ladder or split when more upside is predicted, else everything at Target 1."""
    rr = num(row.get('Reward_Risk'))
    upside = (row.get('Direction') != 'Bearish' and row.get('Intraday_Trend') != 'Bearish'
              and rr is not None and rr >= split_rr)
    if not upside:
        return TARGET1
    if rr >= ladder_rr and row.get('Collapse_Risk') == 'Low' and num(row.get('Sell_Target_4')):
        return LADDER
    return SPLIT


def weakened(row: dict) -> bool:
    """A trade loses its higher targets once the 5 minute trend turns bearish."""
    return row.get('Intraday_Trend') == 'Bearish'


def buy_levels(row: dict, mode: str) -> list[float]:
    """The buy limit prices of an entry mode (one per chunk)."""
    buy1, add, stop = num(row.get('Buy_Start')), num(row.get('Add_Price')), num(row.get('Stop_Exit'))
    if buy1 is None or add is None or stop is None or not stop < add <= buy1:
        return []
    if mode == FULL:
        return [px(buy1)]
    if mode == BOTTOM:
        return [px(add)]
    return [px(buy1), px(add), px(add - 0.5 * (add - stop))]


def targets(levels: dict, mode: str) -> list[float]:
    """The sell targets of an exit mode, Target 1 first."""
    out = [num(levels.get(f'Sell_Target_{i}')) for i in range(1, TARGETS[mode] + 1)]
    return [px(t) for t in out if t is not None]
