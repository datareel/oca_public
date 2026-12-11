# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Ported from open_crypto python/get_market_data/oca_market (reference only), unchanged rules.

Peak-hour tracking: when does each coin (and the market as a whole) usually move?

From hourly candles (30 days by default) every hour of the week (168 buckets, US Eastern) gets:

    n               candles in the bucket
    quote_volume    mean dollar volume (close x volume)
    range_pct       mean (high - low) / open, in %
    ret_pct         mean close / open - 1, in %
    up_frac         share of candles that closed up
    vol_index       quote_volume / the coin's mean hourly dollar volume (1.0 = an average hour)
    range_index     range_pct / the coin's mean hourly range
    activity        0.6 x vol_index + 0.4 x range_index, smoothed over the neighbouring hours

The indexes make coins comparable, so a market profile is the mean of the coins' profiles. A peak
window is a run of consecutive hours with activity at or above a threshold (1.2 = 20% busier than an
average hour). CIP uses the windows to score "peak-hour fit" and to time entries; the website shows
the profile as a heatmap.

Rules-based statistics from past candles, not a prediction.
"""

import math

import pandas as pd

from .sessions import TZ, DAY_NAMES, how_label, hour_of_week, to_local

PROFILE_COLUMNS = ['how', 'day', 'hour', 'label', 'n', 'quote_volume', 'range_pct', 'ret_pct',
                   'up_frac', 'vol_index', 'range_index', 'activity']
WINDOW_COLUMNS = ['start_how', 'end_how', 'hours', 'start', 'end', 'activity', 'ret_pct', 'up_frac']

VOLUME_WEIGHT = 0.6
DEFAULT_THRESHOLD = 1.2


def _empty_profile():
    hows = list(range(168))
    df = pd.DataFrame({'how': hows})
    df['day'] = [DAY_NAMES[h // 24] for h in hows]
    df['hour'] = [h % 24 for h in hows]
    df['label'] = [how_label(h) for h in hows]
    for col in PROFILE_COLUMNS[4:]:
        df[col] = 0 if col == 'n' else math.nan
    return df[PROFILE_COLUMNS]


def build_profile(candles, tz=TZ, smooth=3):
    """
    Hour-of-week profile from hourly candles (columns start, open, high, low, close, volume; start in
    UTC). Buckets with no candles keep NaN values and n = 0.
    """
    prof = _empty_profile()
    df = candles.dropna(subset=['open', 'high', 'low', 'close']).copy()
    df = df[df['open'] > 0]
    if df.empty:
        return prof
    local = pd.to_datetime(df['start'], utc=True).dt.tz_convert(tz)
    df['how'] = local.dt.dayofweek * 24 + local.dt.hour
    df['quote_volume'] = df['close'] * df['volume']
    df['range_pct'] = (df['high'] - df['low']) / df['open'] * 100
    df['ret_pct'] = (df['close'] / df['open'] - 1) * 100
    df['up'] = (df['close'] > df['open']).astype(float)
    g = df.groupby('how').agg(n=('close', 'size'), quote_volume=('quote_volume', 'mean'),
                              range_pct=('range_pct', 'mean'), ret_pct=('ret_pct', 'mean'),
                              up_frac=('up', 'mean'))
    prof = prof.set_index('how')
    prof.update(g)
    prof['n'] = prof['n'].astype(int)
    vol_mean, range_mean = df['quote_volume'].mean(), df['range_pct'].mean()
    prof['vol_index'] = prof['quote_volume'] / vol_mean if vol_mean > 0 else math.nan
    prof['range_index'] = prof['range_pct'] / range_mean if range_mean > 0 else math.nan
    raw = VOLUME_WEIGHT * prof['vol_index'] + (1 - VOLUME_WEIGHT) * prof['range_index']
    prof['activity'] = _circular_smooth(raw, smooth)
    return prof.reset_index()[PROFILE_COLUMNS]


def _circular_smooth(series, width):
    """Centered rolling mean that wraps Sunday 23:00 into Monday 00:00."""
    if not width or width <= 1:
        return series
    half = width // 2
    vals = series.tolist()
    wrapped = pd.Series(vals[-half:] + vals + vals[:half])
    sm = wrapped.rolling(width, center=True, min_periods=1).mean()
    return pd.Series(sm.iloc[half:half + len(vals)].values, index=series.index)


def market_profile(profiles):
    """Mean of several coins' profiles (their index columns), weighting each coin equally."""
    profiles = [p for p in profiles if p is not None and p['n'].sum() > 0]
    out = _empty_profile()
    if not profiles:
        return out
    stack = pd.concat(profiles)
    agg = stack.groupby('how').agg(n=('n', 'sum'), range_pct=('range_pct', 'mean'),
                                   ret_pct=('ret_pct', 'mean'), up_frac=('up_frac', 'mean'),
                                   vol_index=('vol_index', 'mean'), range_index=('range_index', 'mean'),
                                   activity=('activity', 'mean'))
    out = out.set_index('how')
    out.update(agg)
    out['n'] = out['n'].astype(int)
    out['quote_volume'] = math.nan  # dollar volumes of different coins don't add up meaningfully
    return out.reset_index()[PROFILE_COLUMNS]


def peak_windows(profile, threshold=DEFAULT_THRESHOLD, min_hours=1):
    """Runs of consecutive hours with activity >= threshold, busiest first. A run may wrap the week."""
    hot = (profile.set_index('how')['activity'] >= threshold).reindex(range(168), fill_value=False)
    if hot.all():
        return pd.DataFrame([_window(profile, 0, 168)], columns=WINDOW_COLUMNS)
    if not hot.any():
        return pd.DataFrame(columns=WINDOW_COLUMNS)
    # Start the scan at a cold hour so a window that wraps Sunday -> Monday stays in one piece
    first_cold = int(hot.idxmin())
    runs, start = [], None
    for i in range(1, 169):
        how = (first_cold + i) % 168
        if hot[how] and start is None:
            start = first_cold + i
        elif not hot[how] and start is not None:
            runs.append((start, first_cold + i))
            start = None
    rows = [_window(profile, s % 168, e - s) for s, e in runs if e - s >= min_hours]
    df = pd.DataFrame(rows, columns=WINDOW_COLUMNS)
    return df.sort_values('activity', ascending=False).reset_index(drop=True)


def _window(profile, start_how, hours):
    p = profile.set_index('how')
    idx = [(start_how + k) % 168 for k in range(hours)]
    part = p.loc[idx]
    end_how = (start_how + hours) % 168
    return {'start_how': start_how, 'end_how': end_how, 'hours': hours,
            'start': how_label(start_how), 'end': how_label(end_how),
            'activity': part['activity'].mean(), 'ret_pct': part['ret_pct'].mean(),
            'up_frac': part['up_frac'].mean()}


def window_status(windows, now, tz=TZ):
    """
    Where `now` sits relative to the peak windows:
      {'state': 'in', 'window': row, 'hours_left': h}       inside a window
      {'state': 'next', 'window': row, 'hours_until': h}    the next window to start
      {'state': 'none'}                                    no windows
    Hours are whole hours of the week grid.
    """
    if windows is None or windows.empty:
        return {'state': 'none'}
    cur = hour_of_week(now, tz)
    best_next = None
    for _, w in windows.iterrows():
        offset = (cur - int(w['start_how'])) % 168
        if offset < int(w['hours']):
            return {'state': 'in', 'window': w.to_dict(), 'hours_left': int(w['hours']) - offset}
        until = (int(w['start_how']) - cur) % 168
        if best_next is None or until < best_next[0]:
            best_next = (until, w.to_dict())
    return {'state': 'next', 'window': best_next[1], 'hours_until': best_next[0]}


def hour_of_day(profile, weekend=False):
    """24-row view: the weekday (Mon-Fri) or weekend (Sat-Sun) mean per local hour."""
    days = [5, 6] if weekend else [0, 1, 2, 3, 4]
    part = profile[(profile['how'] // 24).isin(days)]
    cols = ['range_pct', 'ret_pct', 'up_frac', 'vol_index', 'range_index', 'activity']
    out = part.groupby('hour').agg({**{c: 'mean' for c in cols}, 'n': 'sum'}).reindex(range(24))
    out.index.name = 'hour'
    return out.reset_index()


def heatmap(profile, value='activity'):
    """7 x 24 table (rows Mon..Sun, columns hour 0..23) for the website heatmap."""
    grid = profile.pivot(index='day', columns='hour', values=value).reindex(DAY_NAMES)
    grid.columns = [f'{h:02d}' for h in grid.columns]
    return grid


def current_bucket(profile, now, tz=TZ):
    """The profile row for the hour `now` falls in."""
    t = to_local(now, tz)
    return profile.set_index('how').loc[t.dayofweek * 24 + t.hour].to_dict()
