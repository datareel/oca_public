# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Coins in play: the activity and setup measures of one coin, its CIP score, direction and swing plan.

A coin is "in play" when it trades far more than usual, moves a lot, has a wide range, and its
busiest hours are now - so traders are watching it. Crypto never closes, so everything is measured
on hourly bars (30 days by default) instead of daily bars with a session open and close:

  Activity (up to 60)
    volume     25  relative volume: the last 24 hours against the coin's average day (4x or more full)
    move       15  the bigger of the 24 hour change and twice the 4 hour change (10% or more full)
    range      10  hourly ATR 14 as a % of price (3% or more full)
    peak fit   10  the coin's own peak-activity hours are now, or start within a couple of hours
  Setup in the coin's direction (up to 40)
    SAR        10  Parabolic SAR on the right side, flipped in the last fresh_bars hours scores full
    MACD       10  MACD on the right side of its signal, crossed in the last fresh_bars hours scores full
    trend       8  ADX 14 of 25 or more with +DI / -DI agreeing scores full
    breakout    8  close beyond the prior 7 day high (long) or low (short)
    liquidity   4  24 hour dollar volume of $50M or more (tight books make clean day trades)

Direction: seven votes (SAR, MACD, EMA 9 vs 20, close vs the day's VWAP, RSI vs 50, +DI vs -DI and the
24 hour change) from -7 to +7: Bullish at +2 or more, Bearish at -2 or less, else Mixed.

Not financial advice: a rules based estimate from public market data.
"""

from __future__ import annotations

import math

import numpy as np
import pandas as pd

from .config import Settings

DIRECTION_ACTION = {'Bullish': 'LONG WATCH', 'Bearish': 'SHORT WATCH'}


def _f(value):
    try:
        v = float(value)
    except (TypeError, ValueError):
        return None
    return None if math.isnan(v) or math.isinf(v) else v


def px(value):
    """A price rounded to 6 significant figures: BTC 67123.4, PEPE 0.0000123456."""
    v = _f(value)
    return np.nan if v is None else float(f"{v:.6g}")


def pstr(value) -> str:
    """A price as text: 67,123.45 / 583.865 / 0.0000125229 (never scientific notation)."""
    v = _f(value)
    if v is None:
        return '-'
    if abs(v) >= 1000:
        return f"{v:,.2f}"
    if abs(v) >= 1e-4:
        return f"{v:.6g}"
    return f"{v:.12f}".rstrip('0')


def bars_since_change(series: pd.Series) -> int | None:
    """Bars since the sign of the series last changed (0 = changed on the last bar)."""
    s = np.sign(series.dropna())
    s = s[s != 0]
    if len(s) < 2:
        return None
    changes = np.flatnonzero(s.to_numpy()[1:] != s.to_numpy()[:-1])
    return None if len(changes) == 0 else int(len(s) - 2 - changes[-1])


def _change(close: pd.Series, bars: int):
    if len(close) <= bars:
        return np.nan
    base = float(close.iloc[-1 - bars])
    return float(close.iloc[-1]) / base - 1 if base else np.nan


def daily_trend(daily: pd.DataFrame) -> str:
    """The bigger picture from US Eastern days: close and EMA 9 both above EMA 20 is Bullish, both below Bearish."""
    if daily is None or len(daily) < 20:
        return 'Mixed'
    close = daily['Close']
    ema9, ema20 = close.ewm(span=9, adjust=False).mean().iloc[-1], close.ewm(span=20, adjust=False).mean().iloc[-1]
    last = close.iloc[-1]
    if last > ema20 and ema9 > ema20:
        return 'Bullish'
    if last < ema20 and ema9 < ema20:
        return 'Bearish'
    return 'Mixed'


def measure(h: pd.DataFrame, daily: pd.DataFrame, snap: dict, settings: Settings, forming: bool = False) -> dict:
    """Every measure of one coin from its hourly bars with indicators, its US Eastern days and its snapshot row.
    forming: the last bar is still trading, so the volume measures (24h volume, RVOL) leave it out (a part hour
    would read low early in every hour); prices and indicators use it."""
    snap = snap or {}
    last, prev = h.iloc[-1], h.iloc[-2]
    close = float(last['Close'])
    quote_vol = h['Close'] * h['Volume']
    if forming and len(quote_vol) > 1:
        quote_vol = quote_vol.iloc[:-1]
    vol_24h = float(quote_vol.iloc[-24:].sum())
    # The average day: every full 24 hour block before the last one
    prior = quote_vol.iloc[:-24]
    days = len(prior) / 24
    avg_day = float(prior.sum() / days) if days >= 3 else np.nan
    window = h.iloc[-24:]
    hist = h.iloc[-1 - settings.breakout_hours:-1]
    high7, low7 = float(hist['High'].max()), float(hist['Low'].min())
    atr = _f(last['ATR_14'])
    full_days = daily[daily['Bars'] >= 20] if daily is not None and 'Bars' in daily else daily
    adr = ((full_days['High'] - full_days['Low']) / full_days['Open']).iloc[-10:].mean() \
        if full_days is not None and len(full_days) else np.nan

    change_24h = _change(h['Close'], 24)
    votes = {
        'Vote_SAR': int(last['SAR_Trend']),
        'Vote_MACD': int(np.sign(last['MACD'] - last['MACD_Signal'])) if _f(last['MACD_Signal']) is not None else 0,
        'Vote_EMA': int(np.sign(last['EMA_9'] - last['EMA_20'])) if _f(last['EMA_20']) is not None else 0,
        'Vote_VWAP': int(np.sign(close - last['VWAP'])) if _f(last['VWAP']) is not None else 0,
        'Vote_RSI': int(np.sign(last['RSI_14'] - 50)) if _f(last['RSI_14']) is not None else 0,
        'Vote_DI': int(np.sign(last['Plus_DI'] - last['Minus_DI'])) if _f(last['Minus_DI']) is not None else 0,
        'Vote_Day': int(np.sign(change_24h)) if change_24h == change_24h else 0,
    }
    direction_score = sum(votes.values())
    direction = 'Bullish' if direction_score >= 2 else 'Bearish' if direction_score <= -2 else 'Mixed'
    span = float(window['High'].max() - window['Low'].min())
    m = {
        'As_Of': h.index[-1].strftime('%Y-%m-%d %H:%M'),
        'Close': close, 'Prev_Close': float(prev['Close']),
        'Change_1h': _change(h['Close'], 1), 'Change_4h': _change(h['Close'], 4), 'Change_24h': change_24h,
        'Change_7d': _change(h['Close'], 168),
        'High_24h': float(window['High'].max()), 'Low_24h': float(window['Low'].min()),
        'Quote_Volume_24h': vol_24h, 'Avg_Day_Quote_Volume': avg_day,
        'RVOL': vol_24h / avg_day if avg_day and avg_day == avg_day else np.nan,
        'ATR_14': atr, 'ATR_Pct': atr / close if atr and close else np.nan,
        'ADR_Pct': float(adr) if adr == adr else np.nan,
        'RSI_14': _f(last['RSI_14']), 'ADX_14': _f(last['ADX_14']),
        'Plus_DI': _f(last['Plus_DI']), 'Minus_DI': _f(last['Minus_DI']),
        'PSAR': _f(last['PSAR']), 'SAR_Trend': int(last['SAR_Trend']),
        'SAR_Flip_Bars': bars_since_change(h['SAR_Trend']),
        'MACD': _f(last['MACD']), 'MACD_Signal': _f(last['MACD_Signal']), 'MACD_Hist': _f(last['MACD_Hist']),
        'MACD_Hist_Prev': _f(prev['MACD_Hist']),
        'MACD_Cross_Bars': bars_since_change(h['MACD_Hist']),
        'EMA_9': _f(last['EMA_9']), 'EMA_20': _f(last['EMA_20']), 'VWAP_Day': _f(last['VWAP']),
        'High_7d': high7, 'Low_7d': low7,
        'Breakout': 'Up' if close > high7 else 'Down' if close < low7 else '',
        'High_30d': float(h['High'].max()), 'Low_30d': float(h['Low'].min()),
        'Close_Location': float((close - window['Low'].min()) / span) if span > 0 else np.nan,
        'Daily_Trend': daily_trend(daily),
        'Name': snap.get('name') or '', 'Symbol': snap.get('symbol') or '',
        'New_Listing': bool(snap.get('new')) if snap.get('new') == snap.get('new') else False,
        'Volume_Change_24h': (_f(snap.get('volume_change_24h_pct')) or 0) / 100
        if _f(snap.get('volume_change_24h_pct')) is not None else np.nan,
        **votes, 'Direction_Score': direction_score, 'Direction': direction,
    }
    m['Dist_30d_High'] = close / m['High_30d'] - 1 if m['High_30d'] else np.nan
    return m


def _steps(value, steps: list[tuple[float, float]]) -> float:
    """Points of the first (threshold, points) step that value reaches; steps from high to low."""
    if value is None or value != value:
        return 0.0
    for threshold, points in steps:
        if value >= threshold:
            return points
    return 0.0


def peak_points(status: dict, soon: int = 2) -> float:
    """Peak-hour fit, 0-10: inside a peak window 10, starting within `soon` hours 7, within 6 hours 4."""
    state = (status or {}).get('state')
    if state == 'in':
        return 10.0
    if state == 'next':
        until = status.get('hours_until', 999)
        return 7.0 if until <= soon else 4.0 if until <= 6 else 0.0
    return 0.0


def score(m: dict, settings: Settings) -> dict:
    """The CIP score parts and total (see the module notes). m['Peak_Status'] comes from peak_hours."""
    side = 1 if m['Direction'] == 'Bullish' else -1 if m['Direction'] == 'Bearish' else \
        (1 if m['Direction_Score'] > 0 else -1 if m['Direction_Score'] < 0 else
         (1 if (_f(m['Change_24h']) or 0) >= 0 else -1))
    fresh = settings.fresh_bars
    move = max(abs(_f(m['Change_24h']) or 0), 2 * abs(_f(m['Change_4h']) or 0))

    sar_aligned = m['SAR_Trend'] == side
    sar = 10 if sar_aligned and m['SAR_Flip_Bars'] is not None and m['SAR_Flip_Bars'] < fresh else 4 if sar_aligned else 0
    hist, hist_prev = m['MACD_Hist'], m['MACD_Hist_Prev']
    macd_aligned = hist is not None and np.sign(hist) == side
    if macd_aligned and m['MACD_Cross_Bars'] is not None and m['MACD_Cross_Bars'] < fresh:
        macd = 10
    elif macd_aligned and hist_prev is not None and (hist - hist_prev) * side > 0:
        macd = 6
    else:
        macd = 3 if macd_aligned else 0
    adx, di_aligned = m['ADX_14'] or 0, m['Vote_DI'] == side
    trend = 8 if adx >= 25 and di_aligned else 5 if adx >= 20 and di_aligned else 2 if adx >= 20 else 0
    if (side > 0 and m['Breakout'] == 'Up') or (side < 0 and m['Breakout'] == 'Down'):
        breakout = 8
    elif (side > 0 and m['Close'] >= 0.98 * m['High_7d']) or (side < 0 and m['Close'] <= 1.02 * m['Low_7d']):
        breakout = 3
    else:
        breakout = 0

    parts = {
        'Score_Volume': _steps(m['RVOL'], [(4, 25), (3, 21), (2, 16), (1.5, 10), (1.2, 5)]),
        'Score_Move': _steps(move, [(0.10, 15), (0.06, 12), (0.03, 8), (0.015, 4)]),
        'Score_Range': _steps(m['ATR_Pct'], [(0.03, 10), (0.02, 7), (0.012, 4), (0.008, 2)]),
        'Score_Peak': peak_points(m.get('Peak_Status'), settings.peak_soon_hours),
        'Score_SAR': sar, 'Score_MACD': macd, 'Score_Trend': trend, 'Score_Breakout': breakout,
        'Score_Liquidity': _steps(m['Quote_Volume_24h'], [(50e6, 4), (10e6, 2)]),
    }
    activity = sum(parts[k] for k in ('Score_Volume', 'Score_Move', 'Score_Range', 'Score_Peak'))
    total = sum(parts.values())
    return {'CIP_Score': round(float(total), 1), 'Activity_Score': float(activity),
            'Setup_Score': float(total - activity), 'Side': 'Long' if side > 0 else 'Short', **parts}


def plan(m: dict, s: dict, settings: Settings) -> dict:
    """
    Action and swing levels. LONG WATCH / SHORT WATCH need a Bullish / Bearish direction and a CIP score
    of min_score or more; anything else is WATCH. Long: enter on a break above the 24 hour high; the stop
    is the Parabolic SAR when it is below the entry and within 1.5 hourly ATR, else 1.5 ATR below; targets
    are 1 and 2 times that risk. Short is the mirror image from the 24 hour low (for reference only: the
    Coinbase trader is spot, long only).
    """
    action = DIRECTION_ACTION.get(m['Direction'], 'WATCH') if s['CIP_Score'] >= settings.min_score else 'WATCH'
    atr = m['ATR_14'] or 0
    out = {'Action': action, 'Entry': np.nan, 'Stop': np.nan, 'Target_1': np.nan, 'Target_2': np.nan,
           'Risk_Per_Unit': np.nan}
    if atr <= 0:
        return out
    long_side = s['Side'] == 'Long'
    entry = m['High_24h'] if long_side else m['Low_24h']
    stop = entry - 1.5 * atr if long_side else entry + 1.5 * atr
    sar = m['PSAR']
    if sar is not None and (stop < sar < entry if long_side else entry < sar < stop):
        stop = sar
    risk = abs(entry - stop)
    sign = 1 if long_side else -1
    out.update({'Entry': px(entry), 'Stop': px(stop), 'Target_1': px(entry + sign * risk),
                'Target_2': px(entry + sign * 2 * risk), 'Risk_Per_Unit': px(risk)})
    return out


def reasons(m: dict, s: dict, settings: Settings) -> str:
    """Plain words for the strongest signals."""
    out = []
    if m['RVOL'] == m['RVOL'] and m['RVOL'] >= 1.5:
        out.append(f"24h volume {m['RVOL']:.1f}x an average day")
    if m['Change_24h'] == m['Change_24h'] and abs(m['Change_24h']) >= 0.03:
        out.append(f"moved {m['Change_24h']:+.1%} in 24h")
    if m['Change_4h'] == m['Change_4h'] and abs(m['Change_4h']) >= 0.02:
        out.append(f"{m['Change_4h']:+.1%} in 4h")
    if s['Score_Peak'] >= 7:
        status = m.get('Peak_Status') or {}
        w = status.get('window') or {}
        out.append('in its peak hours' if status.get('state') == 'in'
                   else f"peak hours start {w.get('start', '')} ET")
    if s['Score_SAR'] == 10:
        bars = m['SAR_Flip_Bars']
        when = 'this hour' if not bars else '1 hour ago' if bars == 1 else f"{bars} hours ago"
        out.append(f"SAR flipped {'up' if m['SAR_Trend'] > 0 else 'down'} {when}")
    if s['Score_MACD'] == 10:
        out.append('fresh MACD cross')
    if s['Score_Breakout'] == 8:
        out.append(f"broke the 7 day {'high' if m['Breakout'] == 'Up' else 'low'}")
    if s['Score_Trend'] == 8:
        out.append(f"strong trend (ADX {m['ADX_14']:.0f})")
    if m.get('New_Listing'):
        out.append('new Coinbase listing')
    rsi = m['RSI_14']
    if rsi is not None and ((s['Side'] == 'Long' and rsi >= 80) or (s['Side'] == 'Short' and rsi <= 20)):
        out.append(f"extended (RSI {rsi:.0f}), chasing risk")
    return '; '.join(out)
