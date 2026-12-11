# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
A summary of a coin's last public trades (owner 11/23: recognize when the bots dominate the chart; oca_prod
cpp/oca_market_db/trade_prints.h's twin). market_follow keeps one line per top 10 coin and pass in
var/oca_market/trades/<ET day>/<P>.jsonl:

    n               trades read (the last 100)        span_sec       seconds from the oldest to the newest
    buy_share       the share of BUY taker trades      median_size    the median size (base units)
    top_size_share  the share of trades with the most common size (bots repeat sizes)
    small_share     the share of trades under $50 (bot slicing)

Patterns, not predictions.
"""

from __future__ import annotations

import calendar
import datetime


def _num(v):
    if isinstance(v, bool):
        return float('nan')
    if isinstance(v, (int, float)):
        return float(v)
    if isinstance(v, str) and v:
        try:
            return float(v)
        except ValueError:
            return float('nan')
    return float('nan')


def summary(pid: str, trades: list, stamp: str) -> dict:
    sizes, size_text, times = [], [], []
    buys = small = 0
    for t in trades:
        if not isinstance(t, dict):
            continue
        px, sz = _num(t.get('price')), _num(t.get('size'))
        if not px > 0 or not sz > 0:
            continue
        sizes.append(sz)
        size_text.append(t['size'] if isinstance(t.get('size'), str) else repr(sz))
        buys += t.get('side') == 'BUY'
        small += px * sz < 50
        s = t.get('time')
        if isinstance(s, str) and len(s[:19]) == 19:
            try:
                times.append(calendar.timegm(datetime.datetime.strptime(s[:19], '%Y-%m-%dT%H:%M:%S').timetuple()))
            except ValueError:
                pass
    n = len(sizes)
    out = {'time': stamp, 'product_id': pid, 'n': n}
    if not n:
        out.update(span_sec=None, buy_share=None, median_size=None, top_size_share=None, small_share=None)
        return out
    count = {}
    for s in size_text:
        count[s] = count.get(s, 0) + 1
    srt = sorted(sizes)
    med = srt[n // 2] if n % 2 else (srt[n // 2 - 1] + srt[n // 2]) / 2
    out.update(span_sec=(max(times) - min(times)) if times else None, buy_share=round(buys / n, 4), median_size=med,
               top_size_share=round(max(count.values()) / n, 4), small_share=round(small / n, 4))
    return out
