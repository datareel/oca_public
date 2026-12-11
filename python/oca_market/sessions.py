# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Ported from open_crypto python/get_market_data/oca_market (reference only), unchanged rules.

Crypto trades 24/7, so OCA labels time by the global sessions that drive volume instead of
pre-market / regular / after hours. All times are US Eastern (America/New_York), like OSA.

    Asia            20:00 - 04:00   (Tokyo, Hong Kong, Singapore)
    Europe          03:00 - 11:30   (London, Frankfurt)
    EU/US overlap   09:30 - 11:30   (usually the busiest hours of the day)
    US              09:30 - 16:00   (US equity hours; ETF flows)
    US evening      16:00 - 20:00
    Weekend         Saturday and Sunday (thin books, lower volume)

The hours are approximate (they do not follow each region's daylight saving changes).
"""

import pandas as pd

TZ = 'America/New_York'

DAY_NAMES = ['Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat', 'Sun']

# (name, start minute of day, end minute of day); a start after the end wraps past midnight
SESSIONS = [
    ('Asia', 20 * 60, 4 * 60),
    ('Europe', 3 * 60, 11 * 60 + 30),
    ('US', 9 * 60 + 30, 16 * 60),
    ('US evening', 16 * 60, 20 * 60),
]
OVERLAP = ('EU/US overlap', 9 * 60 + 30, 11 * 60 + 30)


def to_local(ts, tz=TZ):
    ts = pd.Timestamp(ts)
    if ts.tzinfo is None:
        ts = ts.tz_localize('UTC')
    return ts.tz_convert(tz)


def _inside(minute, start, end):
    if start <= end:
        return start <= minute < end
    return minute >= start or minute < end


def sessions_at(ts, tz=TZ):
    """Every session open at `ts` (a timestamp; naive means UTC), e.g. ['Europe', 'US', 'EU/US overlap']."""
    t = to_local(ts, tz)
    minute = t.hour * 60 + t.minute
    out = [name for name, s, e in SESSIONS if _inside(minute, s, e)]
    if _inside(minute, OVERLAP[1], OVERLAP[2]):
        out.append(OVERLAP[0])
    if t.dayofweek >= 5:
        out.append('Weekend')
    return out


def primary_session(ts, tz=TZ):
    """One label per timestamp: Weekend, then the overlap, US, Europe, Asia, US evening."""
    names = sessions_at(ts, tz)
    for name in ('Weekend', OVERLAP[0], 'US', 'Europe', 'Asia', 'US evening'):
        if name in names:
            return name
    return 'Off-peak'


def hour_of_week(ts, tz=TZ):
    """0 = Monday 00:00-00:59 local ... 167 = Sunday 23:00-23:59 local."""
    t = to_local(ts, tz)
    return t.dayofweek * 24 + t.hour


def how_label(how):
    how = int(how) % 168
    return f'{DAY_NAMES[how // 24]} {how % 24:02d}:00'
