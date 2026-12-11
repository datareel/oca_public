# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The day trade summary (as OSA SIP's summary chart, drawn as inline SVG so it needs no image files, stays
sharp on phones and follows the page's light / dark theme):

  timeline_svg()   the whole top 10 on one 24 hour US Eastern trading day split into the level blocks:
                   each coin's peak windows (when to enter), the 'now' line and price dot, and the
                   flatten time
  levels_grid()    every pick's entry and exit levels: the whole-day plan from its card (buy, add, stop,
                   target 1 and peak) and its own levels for every block of the 24 hour day (buy,
                   sell 1 / sell 2, stop), learned from how it trades in those hours (daytrade.block_levels)
  price_svg()      one pick's last 48 hourly closes with the buy, add, stop, target 1 and peak lines

Rules based estimate from past behavior, not a prediction.
"""

from __future__ import annotations

import datetime

import pandas as pd

from .daytrade import BLOCKS, day_segments
from .htmlkit import esc, num, price

MARKET_TZ = 'America/New_York'
# Timeline layout (SVG user units; the SVG scales to the page width)
W, LEFT, PLOT_END, ROW, TOP = 1000, 112, 980, 34, 46


def _local(when) -> pd.Timestamp:
    t = pd.Timestamp(when)
    return t.tz_localize(MARKET_TZ) if t.tzinfo is None else t.tz_convert(MARKET_TZ)


def _minutes(hhmm: str) -> int:
    hh, mm = (int(x) for x in hhmm.split(':'))
    return hh * 60 + mm


def _hour(h: int) -> str:
    return '12a' if h % 24 == 0 else '12p' if h == 12 else f'{h % 12}{"a" if h < 12 else "p"}'


def _x(minute: float) -> float:
    return LEFT + (PLOT_END - LEFT) * max(0.0, min(1440.0, minute)) / 1440


def timeline_svg(keep: list[dict], day: datetime.date, now, flatten: str = '23:55') -> str:
    """The top list on one trading day (see module notes). Empty string for an empty list."""
    if not keep:
        return ''
    n = len(keep)
    height = TOP + ROW * n + 34
    local = _local(now)
    now_min = local.hour * 60 + local.minute if local.date() == day else None
    out = [f'<svg class="oca-tl" viewBox="0 0 {W} {height}" role="img" '
           f'aria-label="Day trade top {n} for {day:%a %b} {day.day}: peak windows and entry and exit prices">']
    # the 24 hour blocks (the levels grid's columns) with their names and hours, the flatten time and now
    for name, a, b in BLOCKS:
        out.append(f'<text class="oca-tl-axis" x="{(_x(a * 60) + _x(b * 60)) / 2:.1f}" y="{TOP - 28}" '
                   f'text-anchor="middle">{esc(name.replace(" evening", " eve."))}</text>')
    for h in sorted({a for _, a, _ in BLOCKS} | {24}):
        x = _x(h * 60)
        out.append(f'<line class="oca-tl-grid" x1="{x:.1f}" y1="{TOP - 6}" x2="{x:.1f}" y2="{TOP + ROW * n}"/>'
                   f'<text class="oca-tl-axis" x="{x:.1f}" y="{TOP - 11}" text-anchor="middle">{_hour(h)}</text>')
    fx = _x(_minutes(flatten))
    out.append(f'<line class="oca-tl-flat" x1="{fx:.1f}" y1="{TOP - 6}" x2="{fx:.1f}" y2="{TOP + ROW * n}"/>')
    for i, r in enumerate(keep):
        y = TOP + ROW * i + ROW / 2
        out.append(f'<rect class="oca-tl-track" x="{LEFT}" y="{y - 6:.1f}" width="{PLOT_END - LEFT}" height="12" rx="3"/>')
        for a, b in day_segments(r.get('_windows'), day):
            out.append(f'<rect class="oca-tl-win" x="{_x(a * 60):.1f}" y="{y - 6:.1f}" '
                       f'width="{_x(b * 60) - _x(a * 60):.1f}" height="12" rx="3"><title>{esc(r.get("Product"))} '
                       f'peak hours {a:02d}:00-{b % 24:02d}:00 ET</title></rect>')
        if now_min is not None:
            change = num(r.get('Change_4h')) or 0
            cls = 'oca-tl-up' if change > 0 else 'oca-tl-down' if change < 0 else 'oca-tl-flatdot'
            out.append(f'<circle class="{cls}" cx="{_x(now_min):.1f}" cy="{y:.1f}" r="5.5"><title>'
                       f'{esc(r.get("Product"))} now {price(r.get("Close"))}, 4h {change:+.1%}</title></circle>')
        product = esc(r.get('Product') or '')
        out.append(f'<text class="oca-tl-rank" x="22" y="{y + 4:.1f}" text-anchor="end">{r.get("DT_Rank", i + 1)}.</text>'
                   f'<a href="#oca-dt-{product}"><text class="oca-tl-coin" x="28" y="{y + 4:.1f}">{product}</text></a>')
    if now_min is not None:
        nx = _x(now_min)
        out.append(f'<line class="oca-tl-now" x1="{nx:.1f}" y1="{TOP - 6}" x2="{nx:.1f}" y2="{TOP + ROW * n}"/>')
    # legend
    ly = TOP + ROW * n + 22
    out.append(f'<rect class="oca-tl-win" x="{LEFT}" y="{ly - 9}" width="22" height="10" rx="2"/>'
               f'<text class="oca-tl-axis" x="{LEFT + 28}" y="{ly}">peak hours: enter inside</text>'
               f'<circle class="oca-tl-up" cx="{LEFT + 196}" cy="{ly - 4}" r="5"/>'
               f'<circle class="oca-tl-down" cx="{LEFT + 210}" cy="{ly - 4}" r="5"/>'
               f'<text class="oca-tl-axis" x="{LEFT + 222}" y="{ly}">now, up / down 4h</text>'
               f'<line class="oca-tl-flat" x1="{LEFT + 360}" y1="{ly - 10}" x2="{LEFT + 360}" y2="{ly + 2}"/>'
               f'<text class="oca-tl-axis" x="{LEFT + 368}" y="{ly}">flatten {esc(flatten)} ET</text>')
    out.append('</svg>')
    return ''.join(out)


def levels_grid(keep: list[dict], day: datetime.date, now) -> str:
    """Entry and exit levels for every pick in every block of the 24 hour day: buy, sell 1 / sell 2 and
    stop, the coin's peak-hours blocks highlighted and blocks already over today dimmed."""
    if not any(r.get('_blocks') for r in keep):
        return ''
    local = _local(now)
    done_before = local.hour if local.date() == day else 0
    head = '<th scope="col">Whole day<span>card plan</span></th>' + ''.join(f'<th scope="col">{esc(name)}<span>{_hour(a)}&ndash;{_hour(b)}</span></th>' for name, a, b in BLOCKS)
    rows = ''
    for r in keep:
        blocks = {b['Block']: b for b in r.get('_blocks') or []}
        cells = (f'<td class="oca-lv-day"><b class="oca-lv-buy">buy {price(r.get("Buy_Start"))}</b>'
                 f'<span class="oca-lv-buy">add {price(r.get("Add_Price"))}</span>'
                 f'<span class="oca-lv-sell">sell {price(r.get("Sell_Target_1"))} &rarr; {price(r.get("Sell_Target_4"))}</span>'
                 f'<span class="oca-lv-stop">stop {price(r.get("Stop_Exit"))}</span></td>')
        for name, a, b in BLOCKS:
            blk = blocks.get(name) or {}
            cls = ' '.join(c for c in ('oca-lv-peak' if blk.get('In_Peak') else '',
                                       'oca-lv-past' if b <= done_before else '') if c)
            if num(blk.get('Buy')) is None:
                cells += f'<td class="{cls}"><span class="oca-muted">not enough history</span></td>'
                continue
            title = (f"{r.get('Product')} {name}: usual dip {blk.get('Dip_P40', 0):.1%}, usual high "
                     f"+{blk.get('Runup_P50', 0):.1%} from the block's open, {blk.get('Block_Days')} days")
            cells += (f'<td class="{cls}" title="{esc(title)}"><b class="oca-lv-buy">buy {price(blk["Buy"])}</b>'
                      f'<span class="oca-lv-sell">sell {price(blk["Sell_1"])} / {price(blk["Sell_2"])}</span>'
                      f'<span class="oca-lv-stop">stop {price(blk["Stop"])}</span></td>')
        product = esc(r.get('Product') or '')
        rows += (f'<tr><th scope="row" class="oca-tick"><a href="#oca-dt-{product}">{product}</a>'
                 f'<span>now {price(r.get("Close"))}</span></th>{cells}</tr>')
    return (f'<div class="oca-table-wrap"><table class="oca-sum oca-lv"><thead><tr><th scope="col">Coin</th>{head}'
            f'</tr></thead><tbody>{rows}</tbody></table></div>')


def render_summary(keep: list[dict], day: datetime.date, now, flatten: str) -> str:
    """The summary block at the top of the day trade list: the timeline and the levels table."""
    if not keep:
        return ''
    local = _local(now)
    return f"""<section class="oca-dt-summary" aria-label="Day trade summary">
<h3>Summary: entry and exit levels</h3>
<p class="oca-small">{day:%a %b} {day.day}, all 24 hours US Eastern, data as of {local:%H:%M} ET. Teal bars are each
coin's peak hours, the best time to enter. Be flat by {esc(flatten)} ET.</p>
<div class="oca-tl-wrap">{timeline_svg(keep, day, now, flatten)}</div>
<h3 style="margin-top:14px">Entry and exit levels, every block of the day</h3>
<p class="oca-small">Each block's levels come from how the coin usually dips and rises in those hours: buy at or under
the buy price, sell into sell 1 (the usual high) or sell 2 (a strong block), exit at the stop. Highlighted blocks are
the coin's peak hours; dimmed ones are over for today. Levels are measured from the price now: if a block opens well
away from it, shift them by the same percentage. Tap a coin for its full plan.</p>
{levels_grid(keep, day, now)}
</section>"""


def price_svg(r: dict) -> str:
    """One pick's last 48 hourly closes with its level lines (see module notes). Empty without bars."""
    closes = [num(c) for _, c in (r.get('_closes') or [])]
    closes = [c for c in closes if c is not None]
    if len(closes) < 4:
        return ''
    levels = [(k, label, cls) for k, label, cls in (
        ('Sell_Target_4', 'peak', 'oca-pc-sell'), ('Sell_Target_1', 'T1', 'oca-pc-sell'),
        ('Buy_Start', 'buy', 'oca-pc-buy'), ('Add_Price', 'add', 'oca-pc-buy oca-pc-add'),
        ('Stop_Exit', 'stop', 'oca-pc-stop')) if num(r.get(k)) is not None]
    values = closes + [num(r.get(k)) for k, _, _ in levels]
    lo, hi = min(values), max(values)
    if hi <= lo:
        hi = lo * 1.01 or 1.0
    w, h, left, right, top, bottom = 400, 150, 4, 286, 8, 142

    def y(v):
        return bottom - (bottom - top) * (v - lo) / (hi - lo)

    step = (right - left) / (len(closes) - 1)
    points = ' '.join(f'{left + i * step:.1f},{y(c):.1f}' for i, c in enumerate(closes))
    lines = []
    last_label_y = None
    for k, label, cls in levels:            # top to bottom, labels nudged apart so they never overlap
        v = num(r.get(k))
        ly = y(v)
        ty = ly + 3.5 if last_label_y is None else max(ly + 3.5, last_label_y + 11)
        last_label_y = ty
        lines.append(f'<line class="{cls}" x1="{left}" y1="{ly:.1f}" x2="{right}" y2="{ly:.1f}"/>'
                     f'<text class="oca-pc-label {cls}" x="{right + 4}" y="{min(ty, h - 1):.1f}">{label} '
                     f'{price(v)}</text>')
    last = closes[-1]
    return (f'<svg class="oca-pc" viewBox="0 0 {w} {h}" role="img" aria-label="{esc(r.get("Product"))} last '
            f'{len(closes)} hours with the buy, stop and target levels">{"".join(lines)}'
            f'<polyline class="oca-pc-price" points="{points}"/>'
            f'<circle class="oca-pc-now" cx="{right:.1f}" cy="{y(last):.1f}" r="3.5"/></svg>'
            f'<p class="oca-small">Last {len(closes)} hours, hourly closes; dot = latest {price(last)}.</p>')
