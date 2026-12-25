# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The entry gates from the 12/08 early-signals study (oca_prod cpp/oca_trader/early_signals.h's twin). Each gate is a
trade_settings.json key: off (default) / record (a gate_flag line, the entry goes ahead) / block (refused).

    chase_gate   no long on a coin up chase_max_change_24h or more in 24 hours (the CIP Change_24h read), or whose
                 last hour of 5 minute bars ran chase_volume_x times its normal volume without buyers in charge
                 (prints buy share under flow_min_buy_share)
    flow_gate    a long needs the last flow_window_min minutes of trade prints (var/oca_market/trades) at
                 flow_min_buy_share buys or more and a bid-heavy book (var/oca_market/books: 2% bid depth over ask
                 depth >= flow_min_book_ratio)
    btc_gate     no new long when BTC fell btc_drop_4h_pct or more over its last 4 closed hourly bars, or inside
                 no_long_start .. no_long_end ET
    unlock_gate  no long from unlock_days_before days ahead of a token unlock through its end, from
                 $OCA_DATA/etc/oca_unlocks.json: {"unlocks": [{"product", "start", "end", "note", "source"}]}

btc_crash (btc_crash_cancel, the 12/23 simulator night: a DOGE buy ladder filled all 3 legs while BTC fell 6.5% in
20 minutes) reads BTC's closed 5 minute bars of the last btc_crash_min minutes; the trader cancels its working buys.
"""
from __future__ import annotations

import calendar
import dataclasses
import datetime
import json
import math
import os
import re
from zoneinfo import ZoneInfo

ET = ZoneInfo('America/New_York')


def parse_utc(s) -> int:
    """YYYY-MM-DDTHH:MM:SS[.ffffff]Z -> unix seconds (0 = unreadable)."""
    m = re.match(r'^(\d+)-(\d+)-(\d+)T(\d+):(\d+):(\d+)', s if isinstance(s, str) else '')
    if not m:
        return 0
    return int(calendar.timegm(tuple(int(x) for x in m.groups())))


def oca_day(ts: float) -> datetime.date:
    return datetime.datetime.fromtimestamp(ts, ET).date()


def day_lines(d, product: str, now: float) -> list:
    """The JSON lines of <d>/<ET day>/<product>.jsonl for yesterday and today (ET days), oldest first."""
    out = []
    today = oca_day(now)
    for k in (1, 0):
        path = os.path.join(d, (today - datetime.timedelta(days=k)).isoformat(), product + '.jsonl')
        try:
            with open(path, encoding='utf-8', errors='replace') as fh:
                lines = fh.read().splitlines()
        except OSError:
            continue
        for line in lines:
            if not line:
                continue
            try:
                out.append(json.loads(line))
            except ValueError:
                pass
    return out


def fnum(o, k) -> float:
    v = o.get(k) if isinstance(o, dict) else None
    return float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else math.nan


def fstr(o, k) -> str:
    v = o.get(k) if isinstance(o, dict) else None
    return v if isinstance(v, str) else ''


@dataclasses.dataclass
class Flow:
    prints: int = 0
    books: int = 0
    buy_share: float = math.nan
    book_ratio: float = math.nan


def flow(market_dir, product: str, now: float, window_min: int) -> Flow:
    """Order flow over the last window_min minutes: the mean prints buy share and the mean 2% book depth ratio."""
    f = Flow()
    if not market_dir:
        return f
    frm = now - window_min * 60
    bs = lr = 0.0
    for o in day_lines(os.path.join(market_dir, 'trades'), product, now):
        t, b = parse_utc(fstr(o, 'time')), fnum(o, 'buy_share')
        if frm <= t <= now and b == b:
            bs += b
            f.prints += 1
    for o in day_lines(os.path.join(market_dir, 'books'), product, now):
        t, b, a = parse_utc(fstr(o, 'time')), fnum(o, 'bid_depth_2pct_usd'), fnum(o, 'ask_depth_2pct_usd')
        if frm <= t <= now and b > 0 and a > 0:
            lr += math.log(b / a)
            f.books += 1
    if f.prints:
        f.buy_share = bs / f.prints
    if f.books:
        f.book_ratio = math.exp(lr / f.books)       # the geometric mean of bid / ask depth
    return f


def last_hour_volume_x(df) -> float:
    """The last hour of 5 minute bars against the bars before it (NaN with under 4 hours of bars)."""
    if df is None or len(df) < 48:
        return math.nan
    v = [float(x) for x in df['Volume']]
    n = len(v)
    last = before = 0.0
    for x in v[n - 12:]:                    # plain adds, as the C++ (not Python's compensated sum)
        last += x
    for x in v[:n - 12]:
        before += x
    before /= (n - 12)
    return last / (12 * before) if before > 0 else math.nan


def btc_change_4h(market_dir, now: float) -> float:
    """BTC's change over its last 4 closed hourly bars (var/oca_market/candles/ONE_HOUR); NaN when unknown."""
    if not market_dir:
        return math.nan
    c = []
    for o in day_lines(os.path.join(market_dir, 'candles', 'ONE_HOUR'), 'BTC-USD', now):
        t, x = parse_utc(fstr(o, 'start')), fnum(o, 'close')
        if t and t + 3600 <= now and x > 0:
            c.append((t, x))
    c.sort()
    if len(c) < 5 or now - (c[-1][0] + 3600) > 2 * 3600:     # stale bars: no read
        return math.nan
    return c[-1][1] / c[-5][1] - 1


def btc_crash(market_dir, now: float, minutes: int) -> float:
    """BTC's last close against the highest high of its closed 5 minute bars of the last `minutes` minutes
    (var/oca_market/candles/FIVE_MINUTE, market_follow's cache); NaN when unknown (under 3 bars, or the newest bar
    closed over 15 minutes ago)."""
    if not market_dir:
        return math.nan
    c = []
    for o in day_lines(os.path.join(market_dir, 'candles', 'FIVE_MINUTE'), 'BTC-USD', now):
        t, h, x = parse_utc(fstr(o, 'start')), fnum(o, 'high'), fnum(o, 'close')
        if t and t + 300 <= now and t >= now - minutes * 60 - 300 and x > 0 and h > 0:
            c.append((t, h, x))
    c.sort()
    if len(c) < 3 or now - (c[-1][0] + 300) > 15 * 60:
        return math.nan
    return c[-1][2] / max(h for _, h, _ in c) - 1


def hhmm(s) -> int:
    """"HH:MM" -> minutes (-1 = none)."""
    m = re.match(r'^\s*(-?\d+):(-?\d+)', s or '')
    return int(m.group(1)) * 60 + int(m.group(2)) if m else -1


def in_et_window(now: float, start: str, end: str) -> bool:
    a, b = hhmm(start), hhmm(end)
    if a < 0 or b < 0 or a == b:
        return False
    lt = datetime.datetime.fromtimestamp(now, ET)
    m = lt.hour * 60 + lt.minute
    return a <= m < b if a < b else (m >= a or m < b)


def unlock_near(path, product: str, now: float, days_before: int) -> str:
    """A token unlock near: the file's entry for the product whose window (start - days_before .. end) holds today."""
    try:
        with open(path, encoding='utf-8') as fh:
            doc = json.loads(fh.read())
    except (OSError, ValueError):
        return ''
    lst = doc.get('unlocks') if isinstance(doc, dict) else None
    if not isinstance(lst, list):
        return ''
    today = oca_day(now).isoformat()
    for u in lst:
        if fstr(u, 'product') != product:
            continue
        s, e = fstr(u, 'start'), fstr(u, 'end')
        e = e or s
        m = re.match(r'^(\d+)-(\d+)-(\d+)', s)
        if not m:
            continue
        frm = (datetime.date(*(int(x) for x in m.groups())) - datetime.timedelta(days=days_before)).isoformat()
        if frm <= today <= e:
            note = fstr(u, 'note')
            return 'token unlock ' + s + (' to ' + e if e != s else '') + (' (' + note + ')' if note else '')
    return ''


def pct(x: float) -> str:
    return '%+.1f%%' % (100 * x)
