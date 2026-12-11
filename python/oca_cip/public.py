# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Public (derived-only) CIP pages for the open website (owner 2026-11-04, vendor data review: "same look, scrubbed").

The open site may show only OCA's own analysis: no Coinbase price, change or volume, no CoinGecko number, no Fear &
Greed, no data vendor named. The full fragments stay for the User Login area and the desktop apps; this module writes
public copies next to them, from the published CSVs:

  reports/cip_report_public.inc.html          the coins in play page: the day trade cards (scores, badges, entry style,
                                              entry window, warnings without numbers, the plan as % from the start
                                              position with a level chart in %), the 24 hour timeline (peak windows,
                                              no price tooltips), the levels grid in %, the market peak hours heatmap
                                              (OCA's own activity index) and every analyzed coin with OCA's scores
  reports/cip_gainers_<1h|4h|24h>_public.inc.html  the window's gainers OCA analyzed, ranked by OCA's own score
  reports/cip_market_public.json              the market strip without BTC price / change or Fear & Greed

A copy whose html would show a price from its rows is not written (WARNING). OCA_PUBLIC_FRAGMENTS=off skips them.
Tests: python/oca_cip/tests/test_public.py.
"""
from __future__ import annotations

import datetime
import json
import logging
import math
import os
import re
from pathlib import Path

from .daytrade import BLOCKS
from .htmlkit import TABLE_SCRIPT, badge, crumbs, esc, fragment, num, sortable_table
from .storage import atomic_write_text

log = logging.getLogger(__name__)

RISK_BADGE = {'High': 'oca-sell', 'Moderate': 'oca-warn', 'Low': 'oca-buy'}
PRICE_KEYS = ('Reference_Price', 'Buy_Start', 'Add_Price', 'Stop_Exit', 'Average_Entry', 'Sell_Target_1',
              'Sell_Target_2', 'Sell_Target_3', 'Sell_Target_4', 'Resistance', 'Close', 'Price', 'Entry', 'Stop',
              'Target_1', 'Target_2', 'Prev_Close', 'High_24h', 'Low_24h', 'EMA_9', 'EMA_20', 'VWAP_Day', 'High_7d',
              'Low_7d', 'High_30d', 'Low_30d', 'PSAR', 'Buy', 'Sell_1', 'Sell_2', 'ATR_14')
ANALYZED_COLUMNS = [('Rank', '#', 'int'), ('Product', 'Coin', 'ticker'), ('CIP_Score', 'CIP score', 'score'),
                    ('Direction', 'Direction', 'badge'), ('Action', 'Action', 'badge'),
                    ('Activity_Score', 'Activity', 'int'), ('Setup_Score', 'Setup', 'int'),
                    ('Peak_Text', 'Peak hours', 'text'), ('Daily_Trend', 'Daily trend', 'badge'), ('Name', 'Name', 'text')]
GAINER_COLUMNS = [('Rank', '#', 'int'), ('Product', 'Coin', 'ticker'), ('Name', 'Name', 'wrap'),
                  ('OCA_Score', 'OCA score', 'score'), ('Collapse_Risk', 'Collapse risk', 'text'),
                  ('Top10', 'In the top 10', 'text')]
WINDOW_TITLES = {'1h': 'Gainers, last hour', '4h': 'Gainers, last 4 hours', '24h': 'Gainers, last 24 hours'}
MARKET_DROP = ('BTC_Price', 'BTC_Change_24h', 'Fear_Greed')
_DIGIT = re.compile(r'\d')


def enabled() -> bool:
    return os.environ.get('OCA_PUBLIC_FRAGMENTS', 'on').strip().lower() not in ('off', '0', 'no', 'false')


def _rel(value, base):
    v, b = num(value), num(base)
    return None if v is None or not b else v / b - 1


def _p(x, signed: bool = True) -> str:
    return '&ndash;' if x is None else (f'{x:+.1%}' if signed else f'{x:.1%}')


def rows_from_csv(path) -> list[dict]:
    import pandas as pd
    path = Path(path)
    if not path.exists():
        return []
    rows = []
    for r in pd.read_csv(path, float_precision='round_trip').to_dict(orient='records'):
        r = {k: (None if isinstance(v, float) and math.isnan(v) else v) for k, v in r.items()}
        for k in ('Warnings', 'Exit_Rules'):
            if isinstance(r.get(k), str):
                r[k] = [x.strip() for x in r[k].split(';') if x.strip()]
        rows.append(r)
    return rows


def _fmt(v) -> list[str]:
    """The ways a price can be printed (htmlkit.price and plain formats)."""
    out = set()
    if v >= 1:
        out |= {f'{v:,.2f}', f'{v:.2f}'}
    else:
        out |= {f'{v:.6g}', f'{v:.4f}'.rstrip('0')}
    return [s for s in out if len(s.replace('.', '').replace(',', '').strip('0')) >= 3]


def price_leaks(rows: list[dict], html: str) -> list[str]:
    text = re.sub(r'<script.*?</script>', '', html, flags=re.S)
    return [f"{r.get('Product')} {k}" for r in rows for k in PRICE_KEYS
            if isinstance(r.get(k), (int, float)) and r[k] > 0 and any(f in text for f in _fmt(float(r[k])))]


# ----------------------------------------------------------------------------------------------- the cards
def plan_svg(r: dict) -> str:
    """The card's level chart without a price line: the plan's levels in % from the start position."""
    buy = num(r.get('Buy_Start'))
    if not buy:
        return ''
    levels = [(k, label, cls) for k, label, cls in (
        ('Sell_Target_4', 'peak', 'oca-pc-sell'), ('Sell_Target_1', 'T1', 'oca-pc-sell'),
        ('Buy_Start', 'start', 'oca-pc-buy'), ('Add_Price', 'add', 'oca-pc-buy oca-pc-add'),
        ('Stop_Exit', 'stop', 'oca-pc-stop')) if num(r.get(k)) is not None]
    values = [100 * (_rel(r.get(k), buy) or 0) for k, _, _ in levels]
    lo, hi = min(values), max(values)
    if hi <= lo:
        return ''
    w, h, left, right, top, bottom = 400, 150, 4, 286, 8, 142
    y = lambda v: bottom - (bottom - top) * (v - lo) / (hi - lo)     # noqa: E731
    lines, last_label_y = [], None
    for (k, label, cls), v in zip(levels, values):
        ly = y(v)
        ty = ly + 3.5 if last_label_y is None else max(ly + 3.5, last_label_y + 11)
        last_label_y = ty
        lines.append(f'<line class="{cls}" x1="{left}" y1="{ly:.1f}" x2="{right}" y2="{ly:.1f}"/>'
                     f'<text class="oca-pc-label {cls}" x="{right + 4}" y="{min(ty, h - 1):.1f}">{label} {v:+.1f}%</text>')
    return (f'<svg class="oca-pc" viewBox="0 0 {w} {h}" role="img" aria-label="{esc(r.get("Product"))} plan levels in '
            f'% from the start position">{"".join(lines)}</svg>'
            f'<p class="oca-small">The plan in % from your own start price.</p>')


def card(r: dict) -> str:
    name = esc(r.get('Product') or '')
    buy = r.get('Buy_Start')
    targets = ''.join(f'<li><b>{"Peak" if i == 4 else f"Target {i}"}</b> {_p(_rel(r.get(f"Sell_Target_{i}"), buy))}</li>'
                      for i in range(1, 5))
    warns = [w for w in (r.get('Warnings') or []) if not _DIGIT.search(str(w))]
    warn_html = ('<div class="oca-dt-warn" role="alert"><b>Warning</b><ul>'
                 + ''.join(f'<li>{esc(w)}</li>' for w in warns) + '</ul></div>') if warns else ''
    stop = _rel(r.get('Stop_Exit'), buy)
    rules = [f"EXIT the whole position if it trades {_p(-stop if stop is not None else None, False)} below the start "
             "price; never add below the stop.",
             'It is a day trade: be flat by 23:55 ET, win or lose.']
    window = r.get('Entry_Window')
    window_html = (f'<div class="oca-dt-timing"><div><span>Entry window (peak hours)</span><b>{esc(window)}</b></div>'
                   + (f'<div><span>Size</span><b>{num(r.get("Size_Factor")) or 1:.0%} (weekend)</b></div>'
                      if r.get('Weekend') is True or str(r.get('Weekend')).lower() == 'true' else '') + '</div>') \
        if window else ''
    style = r.get('Entry_Style') or ''
    style_cls = {'Full size': 'oca-buy', 'Scale in': 'oca-warn', 'Hold off': 'oca-sell'}.get(style, '')
    note = r.get('Entry_Style_Note') or ''
    style_html = (f'<p class="oca-dt-style">{badge("Entry: " + style, style_cls)} '
                  f'<span class="oca-small">{esc("" if _DIGIT.search(note) else note)}</span></p>') if style else ''
    state = str(r.get('Peak_State') or '')
    until = num(r.get('Peak_Hours_Until'))
    peak_badge = badge('In peak hours' if state == 'in' else 'Peak hours soon'
                       if state == 'next' and until is not None and until <= 2 else '', 'oca-buy')
    rr = num(r.get('Reward_Risk'))
    peak = num(r.get('Gain_To_Peak_Pct'))
    return f"""<div class="oca-card oca-dt" id="oca-dt-{name}">
<div class="oca-dt-head"><span class="oca-dt-rank">{esc(r.get('DT_Rank', ''))}</span><h3>{name}</h3>
<span class="oca-muted oca-dt-company">{esc(r.get('Name') or '')}</span>
<span class="oca-dt-score" title="Day trade score 0-100: the move, volume, momentum, peak hours, setup, liquidity and catalysts for today's trade.">
<small>day trade</small> {num(r.get('Day_Trade_Score')) or 0:.0f}</span></div>
<div class="oca-badges">{peak_badge}{badge(f"Collapse risk {str(r.get('Collapse_Risk') or '').lower()}",
                                         RISK_BADGE.get(r.get('Collapse_Risk'), ''))}</div>
<div class="oca-dt-plan">
<div class="oca-dt-buy"><span>Start position</span><b>your start price</b>
<span title="A deeper dip to add a chunk into, lowering your cost per coin - not averaging down a full position">Add (cost remediation)</span><b>{_p(_rel(r.get('Add_Price'), buy))}</b></div>
<div class="oca-dt-stop"><span>Stop / exit</span><b>{_p(stop)}</b>
<span>Risk from blended cost {_p(num(r.get('Risk_From_Average_Pct')), False)}</span></div>
<div class="oca-dt-sell"><span>Sell 25% at each</span><ol>{targets}</ol></div>
</div>
{plan_svg(r)}
{style_html}
{window_html}
{warn_html}
<ul class="oca-dt-rules">{''.join(f'<li>{x}</li>' for x in rules)}</ul>
<p class="oca-small">Up to the peak {_p(peak, False) if peak is not None else '&ndash;'} from the start position{
        f" &middot; reward / risk {rr:.1f}" if rr is not None else ''}</p>
</div>"""


# ----------------------------------------------------------------------------------------------- summary block
def _scrub(r: dict) -> dict:
    out = dict(r)
    for k in PRICE_KEYS + ('Change_1h', 'Change_4h', 'Change_24h'):
        out[k] = None
    s, e = num(r.get('Peak_Start_How')), num(r.get('Peak_End_How'))
    out['_windows'] = [(int(s), int((e - s) % 168) or 168)] if s is not None and e is not None else []
    return out


def timeline(keep: list[dict], day, now) -> str:
    """summary.timeline_svg on rows without prices or changes, with the price tooltips removed."""
    from . import summary
    svg = summary.timeline_svg([_scrub(r) for r in keep], day, now)
    svg = re.sub(r'<title>[^<]* now [^<]*</title>', '', svg)        # 'COIN now <price>, 4h <change>'
    svg = re.sub(r'<circle class="oca-tl-(up|down)"', '<circle class="oca-tl-flatdot"', svg)
    return svg.replace('now, up / down 4h', 'now').replace('entry and exit prices', 'entry and exit levels')


def levels_grid(keep: list[dict], blocks: list[dict], day, now) -> str:
    """The levels grid in % from each coin's start position: the day plan and every block's buy / sells / stop."""
    by = {}
    for b in blocks:
        by.setdefault(b.get('Product'), {})[b.get('Block')] = b
    if not by:
        return ''
    from .summary import _hour, _local
    local = _local(now)
    done_before = local.hour if local.date() == day else 0
    head = '<th scope="col">Whole day<span>card plan</span></th>' + ''.join(
        f'<th scope="col">{esc(name)}<span>{_hour(a)}&ndash;{_hour(b)}</span></th>' for name, a, b in BLOCKS)
    rows = ''
    for r in keep:
        buy = r.get('Buy_Start')
        cells = (f'<td class="oca-lv-day"><b class="oca-lv-buy">start 0%</b>'
                 f'<span class="oca-lv-buy">add {_p(_rel(r.get("Add_Price"), buy))}</span>'
                 f'<span class="oca-lv-sell">sell {_p(_rel(r.get("Sell_Target_1"), buy))} &rarr; '
                 f'{_p(_rel(r.get("Sell_Target_4"), buy))}</span>'
                 f'<span class="oca-lv-stop">stop {_p(_rel(r.get("Stop_Exit"), buy))}</span></td>')
        mine = by.get(r.get('Product'), {})
        for name, a, b in BLOCKS:
            blk = mine.get(name) or {}
            peak = blk.get('In_Peak') is True or str(blk.get('In_Peak')).lower() == 'true'
            cls = ' '.join(c for c in ('oca-lv-peak' if peak else '', 'oca-lv-past' if b <= done_before else '') if c)
            if num(blk.get('Buy')) is None:
                cells += f'<td class="{cls}"><span class="oca-muted">not enough history</span></td>'
                continue
            cells += (f'<td class="{cls}"><b class="oca-lv-buy">buy {_p(_rel(blk["Buy"], buy))}</b>'
                      f'<span class="oca-lv-sell">sell {_p(_rel(blk["Sell_1"], buy))} / {_p(_rel(blk["Sell_2"], buy))}</span>'
                      f'<span class="oca-lv-stop">stop {_p(_rel(blk["Stop"], buy))}</span></td>')
        product = esc(r.get('Product') or '')
        rows += f'<tr><th scope="row" class="oca-tick"><a href="#oca-dt-{product}">{product}</a></th>{cells}</tr>'
    return (f'<div class="oca-table-wrap"><table class="oca-sum oca-lv"><thead><tr><th scope="col">Coin</th>{head}'
            f'</tr></thead><tbody>{rows}</tbody></table></div>')


def _heatmap_from(full_html: str) -> str:
    """The market peak hours heatmap (OCA's own hourly activity index) cut out of the full report."""
    m = re.search(r'<h2[^>]*>Market peak hours \(US Eastern\)</h2>(.*?)<h2[^>]*>Every analyzed coin', full_html, re.S)
    return m.group(1).strip() if m else ''


def _regime(market: dict) -> str:
    parts = []
    if market.get('Session'):
        parts.append(f'<span class="oca-session">Session <b>{esc(market["Session"])}</b></span>')
    if market.get('Market_Peak'):
        parts.append(f'<span class="oca-session">Market peak hours <b>{esc(market["Market_Peak"])}</b></span>')
    return f'<div class="oca-stats">{"".join(parts)}</div>'


def render_report(keep: list[dict], candidates: list[dict], blocks: list[dict], market: dict, heatmap: str, day, now,
                  generated: str) -> str:
    ranked = sorted(candidates, key=lambda r: (-(num(r.get('CIP_Score')) or 0), str(r.get('Product'))))
    analyzed = [{'Rank': i, **{k: r.get(k) for k, _l, _t in ANALYZED_COLUMNS if k != 'Rank'}}
                for i, r in enumerate(ranked, start=1)]
    n_long = sum(1 for r in candidates if r.get('Action') == 'LONG WATCH')
    n_short = sum(1 for r in candidates if r.get('Action') == 'SHORT WATCH')
    heading = f"Day trade top {len(keep) or 10} for {day:%a %b} {day.day}"
    cards = ''.join(card(r) for r in keep)
    summary = ''
    if keep:
        local = now.astimezone() if now.tzinfo else now
        summary = f"""<section class="oca-dt-summary" aria-label="Day trade summary">
<h3>Summary: entry and exit levels</h3>
<p class="oca-small">{day:%a %b} {day.day}, all 24 hours US Eastern, as of {local:%H:%M} ET. Teal bars are each coin's
peak hours, the best time to enter. Be flat by 23:55 ET.</p>
<div class="oca-tl-wrap">{timeline(keep, day, now)}</div>
<h3 style="margin-top:14px">Entry and exit levels, every block of the day</h3>
<p class="oca-small">Each block's levels in % from the coin's start position, from how it usually dips and rises in
those hours. Highlighted blocks are the coin's peak hours; dimmed ones are over for today.</p>
{levels_grid(keep, blocks, day, now)}
</section>"""
    body = f"""{crumbs(('Coins in play', None))}
<h1>Coins in play</h1>
<p class="oca-sub">Coins traders are watching now, scored by OCA: activity, setup and direction, and their busiest hours
starting. Crypto trades 24/7; the day trade top 10 below is the list to trade. Levels are percentages from your own
start price. Prices and charts of prices are not shown here. Education and research only, not financial advice.
Updated {esc(generated)} ET</p>
{_regime(market)}
<div class="oca-stats">{badge(f'{n_long} long watch', 'oca-buy')}{badge(f'{n_short} short watch', 'oca-short')}
{badge(f'{len(candidates)} analyzed', '')}</div>
<h2 style="margin-top:22px">{esc(heading)}</h2>
<p class="oca-sub">The coins most likely to run in this trading day, best first. Each coin's <b>entry window</b> is its
own peak-activity hours, learned from the last 30 days: enter inside it. Buy the start position, add a chunk at the add
level only on an uncertain bounce, sell a quarter at each target up to the peak, and get out at the stop, no
exceptions.</p>
{summary}
<div class="oca-dt-grid">{cards or '<p class="oca-muted">No day trade setups scored high enough.</p>'}</div>
<h2 style="margin-top:22px">Market peak hours (US Eastern)</h2>
{heatmap}
<h2 style="margin-top:22px">Every analyzed coin</h2>
<p class="oca-small">Ranked by CIP score: how much a coin is in play. The day trade list above uses its own day trade
score.</p>
{sortable_table('oca-cip-all', ANALYZED_COLUMNS, analyzed, 'CIP_Score', empty='No coins.')}
{TABLE_SCRIPT}"""
    return fragment('cip', body)


def gainer_rows(gainers: list[dict], keep: list[dict], candidates: list[dict]) -> list[dict]:
    top = {r.get('Product'): r for r in keep}
    cand = {r.get('Product'): r for r in candidates}
    rows = []
    for g in gainers:
        p = g.get('Product')
        if p in top:
            score, risk, in_top = num(top[p].get('Day_Trade_Score')), top[p].get('Collapse_Risk') or '', 'yes'
        elif p in cand:
            score, risk, in_top = num(cand[p].get('CIP_Score')), '', 'no'
        else:
            continue
        rows.append({'Product': p, 'Name': g.get('Name') or '', 'OCA_Score': score, 'Collapse_Risk': risk, 'Top10': in_top})
    rows.sort(key=lambda r: -(r['OCA_Score'] or 0))
    for i, r in enumerate(rows, start=1):
        r['Rank'] = i
    return rows


def render_gainers(window: str, rows: list[dict], generated: str) -> str:
    title = WINDOW_TITLES.get(window, 'Gainers')
    body = (f'<h2>{esc(title)}</h2>\n<p class="oca-sub">The window\'s gainers that OCA analyzed, ranked by OCA\'s own score. '
            f'A screen, not a buy list. Prices, changes and volume are not shown here. Updated {esc(generated)}.</p>\n'
            f"{sortable_table(f'oca-cip-gainers-{window}', GAINER_COLUMNS, rows, 'OCA_Score', search=False, empty='No analyzed gainers yet.')}\n"
            f'{TABLE_SCRIPT}')
    return fragment('gainers', body)


# ----------------------------------------------------------------------------------------------- writing
def _newer(out: Path, *sources: Path) -> bool:
    srcs = [s.stat().st_mtime for s in sources if s.exists()]
    return bool(srcs) and (not out.exists() or out.stat().st_mtime < max(srcs))


def _write(path: Path, html: str, rows: list[dict], what: str, exempt: str = '') -> bool:
    """exempt: a part of the html checked separately (the heatmap: OCA's own activity index, '1.31x an average hour',
    can read like a coin's price)."""
    leaks = price_leaks(rows, html.replace(exempt, '') if exempt else html)
    if leaks:
        log.warning("public %s skipped: price found (%s); the open site keeps the older copy", what, ', '.join(leaks[:5]))
        return False
    atomic_write_text(path, html)
    return True


def write_all(reports, now=None, generated: str | None = None) -> list[str]:
    """Every public copy whose sources are newer than it (see the module notes)."""
    reports, done = Path(reports), []
    now = now or datetime.datetime.now().astimezone()
    if hasattr(now, 'to_pydatetime'):   # a pandas Timestamp (the run's clock): astimezone() fails on it in pandas 3
        now = now.to_pydatetime()
    dt_csv, cand_csv, blk_csv = (reports / 'cip_daytrade_top10.csv', reports / 'cip_candidates.csv',
                                 reports / 'cip_daytrade_levels_24h.csv')
    keep, candidates = rows_from_csv(dt_csv), rows_from_csv(cand_csv)
    mk, mk_out = reports / 'cip_market.json', reports / 'cip_market_public.json'
    market = {}
    if mk.exists():
        try:
            market = json.loads(mk.read_text())
        except ValueError:
            market = {}
        if _newer(mk_out, mk):
            atomic_write_text(mk_out, json.dumps({k: v for k, v in market.items() if k not in MARKET_DROP}, indent=1))
            done.append('market')
    out = reports / 'cip_report_public.inc.html'
    if _newer(out, dt_csv, cand_csv, blk_csv):
        day = (datetime.date.fromisoformat(str(keep[0]['Trading_Day'])[:10]) if keep and keep[0].get('Trading_Day')
               else now.date())
        full = reports / 'cip_report.inc.html'
        heat = _heatmap_from(full.read_text()) if full.exists() else ''
        when = generated or datetime.datetime.fromtimestamp(dt_csv.stat().st_mtime).strftime('%Y-%m-%d %H:%M:%S') \
            if dt_csv.exists() else ''
        html = render_report(keep, candidates, rows_from_csv(blk_csv), market, heat, day, now, when)
        if _write(out, html, keep + candidates + rows_from_csv(blk_csv), 'coins in play', heat):
            done.append('report')
    for w in WINDOW_TITLES:
        src, out = reports / f'cip_gainers_{w}.csv', reports / f'cip_gainers_{w}_public.inc.html'
        if not _newer(out, src):
            continue
        gainers = rows_from_csv(src)
        when = generated or datetime.datetime.fromtimestamp(src.stat().st_mtime).strftime('%Y-%m-%d %H:%M:%S')
        if _write(out, render_gainers(w, gainer_rows(gainers, keep, candidates), when), gainers, f'gainers {w}'):
            done.append(f'gainers-{w}')
    return done
