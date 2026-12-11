# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA clock. Crypto trades 24/7; OCA keeps a trading day so plans, ledgers and databases are organized by day.

  OCA day     the US Eastern calendar day (America/New_York, DST aware)
  flatten     every day trade is closed by the flatten time, 23:55 ET by default (settings key flatten_time)
  plan day    a plan made before the flatten is for today, after it for tomorrow (open_crypto's trading_day)
  weekend     Saturday and Sunday OCA days: flagged, the trader takes weekend_size

The C++ twin (oca_prod cpp/oca_common clock) uses the same rules; tests/test_clock.py holds the shared cases.
"""

import datetime

try:
    from zoneinfo import ZoneInfo
except ImportError:  # pragma: no cover - Python < 3.9
    raise ImportError('oca_common.clock needs Python 3.9+ (zoneinfo)')

MARKET_TZ = 'America/New_York'
ET = ZoneInfo(MARKET_TZ)
UTC = datetime.timezone.utc
DEFAULT_FLATTEN = '23:55'


def parse_hhmm(text):
    """'23:55' -> (23, 55); raises ValueError on anything else."""
    parts = str(text).strip().split(':')
    if len(parts) != 2:
        raise ValueError('time must be HH:MM: %r' % (text,))
    hh, mm = int(parts[0]), int(parts[1])
    if not (0 <= hh <= 23 and 0 <= mm <= 59):
        raise ValueError('time out of range: %r' % (text,))
    return hh, mm


def to_et(when=None):
    """A datetime in US Eastern. None = now; a naive datetime is taken as UTC."""
    if when is None:
        when = datetime.datetime.now(UTC)
    elif when.tzinfo is None:
        when = when.replace(tzinfo=UTC)
    return when.astimezone(ET)


def oca_day(when=None):
    """The OCA day (a datetime.date) that a moment belongs to: its US Eastern calendar day."""
    return to_et(when).date()


def is_weekend(day):
    return day.weekday() >= 5


def flatten_at(day, flatten=DEFAULT_FLATTEN):
    """The flatten moment of an OCA day, as an aware ET datetime."""
    hh, mm = parse_hhmm(flatten)
    return datetime.datetime(day.year, day.month, day.day, hh, mm, tzinfo=ET)


def plan_day(when=None, flatten=DEFAULT_FLATTEN):
    """
    The day a plan made at `when` is for: (day, label, weekend). Before the flatten time it is today ('today'),
    from the flatten time on it is tomorrow ('tomorrow'). The same rule as open_crypto daytrade.trading_day.
    """
    local = to_et(when)
    hh, mm = parse_hhmm(flatten)
    if local.hour * 60 + local.minute < hh * 60 + mm:
        day, label = local.date(), 'today'
    else:
        day, label = local.date() + datetime.timedelta(days=1), 'tomorrow'
    return day, label, is_weekend(day)


def day_bounds(day):
    """(start, end) of an OCA day as aware UTC datetimes; end is the next day's start (23 or 25 hours on DST days)."""
    start = datetime.datetime(day.year, day.month, day.day, tzinfo=ET)
    nxt = day + datetime.timedelta(days=1)
    end = datetime.datetime(nxt.year, nxt.month, nxt.day, tzinfo=ET)
    return start.astimezone(UTC), end.astimezone(UTC)


def stamp(when=None):
    """ISO 8601 ET time stamp to the second, the form OCA writes in files: 2026-11-18T21:15:00-05:00."""
    return to_et(when).replace(microsecond=0).isoformat()
