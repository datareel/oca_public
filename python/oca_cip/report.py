# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The coins in play pages, as include fragments for the PHP site (and stand-alone pages from disk):

  cip_report.inc.html        market regime, the day trade top 10 cards, the peak-hours heatmap and every analyzed coin
  cip_gainers_<w>.inc.html   gainers over the last 1h, 4h and 24h, biggest first (a screen, not a buy list)
  cip_peak_hours.inc.html    the market peak-hours heatmap and windows on their own

Styled by oca_cip.css (every rule scoped to .oca).
"""

from __future__ import annotations

import pandas as pd

from .htmlkit import TABLE_SCRIPT, badge, crumbs, esc, fragment, num, pct, price, sortable_table
from .summary import price_svg, render_summary

TITLE = 'Coins in play'
DESCRIPTION = 'Day trade top 10: coins in play with buy, stop and sell targets for the trading day, timed to peak hours'
DAY_NAMES = ['Mon', 'Tue', 'Wed', 'Thu', 'Fri', 'Sat', 'Sun']

ALL_COLUMNS = [
    ('Product', 'Coin', 'ticker'), ('CIP_Score', 'CIP score', 'score'), ('Direction', 'Direction', 'badge'),
    ('Action', 'Action', 'badge'), ('Activity_Score', 'Activity', 'int'), ('Setup_Score', 'Setup', 'int'),
    ('Close', 'Price', 'price'), ('Change_1h', '1h', 'spct'), ('Change_4h', '4h', 'spct'),
    ('Change_24h', '24h', 'spct'), ('Change_7d', '7d', 'spct'), ('RVOL', 'Rel. volume', 'dec1'),
    ('Quote_Volume_24h', '24h $ volume', 'big'), ('ATR_Pct', 'Hourly ATR %', 'pct'), ('RSI_14', 'RSI (1h)', 'dec1'),
    ('ADX_14', 'ADX (1h)', 'dec1'), ('Peak_Text', 'Peak hours', 'text'), ('Daily_Trend', 'Daily trend', 'badge'),
    ('Name', 'Name', 'text'),
]
GAINER_TABLE = [
    ('Rank', '#', 'int'), ('Product', 'Coin', 'ticker'), ('Change', 'Change', 'spct'), ('Price', 'Price', 'price'),
    ('Quote_Volume_24h', '24h $ volume', 'big'), ('RVOL', 'Rel. volume', 'dec1'), ('Name', 'Name', 'wrap'),
]
WINDOW_TITLES = {'1h': 'Gainers, last hour', '4h': 'Gainers, last 4 hours', '24h': 'Gainers, last 24 hours'}

RISK_BADGE = {'High': 'oca-sell', 'Moderate': 'oca-warn', 'Low': 'oca-buy'}


def _gain(value, base) -> str:
    v, b = num(value), num(base)
    return '' if v is None or not b else f' <span class="oca-up">{v / b - 1:+.1%}</span>'


def regime(market: dict, generated: str) -> str:
    """Market regime strip: the session now, BTC 24h, Fear & Greed, market peak hours."""
    parts = []
    if market.get('Session'):
        parts.append(f'<span class="oca-session">Session <b>{esc(market["Session"])}</b></span>')
    btc = num(market.get('BTC_Change_24h'))
    if btc is not None:
        parts.append(f'<span class="oca-session">BTC 24h {pct(btc, 1, signed=True)}</span>')
    fg = market.get('Fear_Greed')
    if fg:
        parts.append(f'<span class="oca-session">Fear &amp; Greed <b>{esc(fg.get("value"))}</b> '
                     f'{esc(fg.get("label", ""))}</span>')
    if market.get('Market_Peak'):
        parts.append(f'<span class="oca-session">Market peak hours <b>{esc(market["Market_Peak"])}</b></span>')
    return f'<div class="oca-stats">{"".join(parts)}</div>'


def _card(r: dict, ticker_base: str) -> str:
    name = esc(r['Product'])
    facts = [f"Reference {price(r.get('Reference_Price'))}",
             f"24h {pct(r.get('Change_24h'), 1, signed=True)}", f"4h {pct(r.get('Change_4h'), 1, signed=True)}",
             f"volume {num(r.get('RVOL')) or 0:.1f}x"]
    spread = num(r.get('Spread_Pct'))
    if spread is not None:
        facts.append(f"spread {spread:.2f}%")
    buy1 = r.get('Buy_Start')
    targets = ''.join(
        f'<li><b>{"Peak" if i == 4 else f"Target {i}"}</b> {price(r.get(f"Sell_Target_{i}"))}'
        f'{_gain(r.get(f"Sell_Target_{i}"), buy1)}</li>' for i in range(1, 5))
    warnings = r.get('Warnings') or []
    warn_html = ('<div class="oca-dt-warn" role="alert"><b>Warning</b><ul>' +
                 ''.join(f'<li>{esc(w)}</li>' for w in warnings) + '</ul></div>') if warnings else ''
    rules = ''.join(f'<li>{esc(x)}</li>' for x in r.get('Exit_Rules') or [])
    state = (r.get('Peak_Status') or {}).get('state')
    peak_badge = badge('In peak hours' if state == 'in' else 'Peak hours soon'
                       if state == 'next' and (r.get('Peak_Status') or {}).get('hours_until', 99) <= 2 else '',
                       'oca-buy')
    window = r.get('Entry_Window')
    window_html = (f'<div class="oca-dt-timing"><div><span>Entry window (peak hours)</span><b>{esc(window)}</b></div>'
                   + (f'<div><span>Size</span><b>{num(r.get("Size_Factor")) or 1:.0%} (weekend)</b></div>'
                      if r.get('Weekend') else '') + '</div>') if window else ''
    style = r.get('Entry_Style') or ''
    style_cls = {'Full size': 'oca-buy', 'Scale in': 'oca-warn', 'Hold off': 'oca-sell'}.get(style, '')
    style_html = (f'<p class="oca-dt-style">{badge("Entry: " + style, style_cls)} '
                  f'<span class="oca-small">{esc(r.get("Entry_Style_Note") or "")}</span></p>') if style else ''
    rr = num(r.get('Reward_Risk'))
    return f"""<article class="oca-card oca-dt" id="oca-dt-{name}">
<div class="oca-dt-head"><span class="oca-dt-rank">{r.get('DT_Rank', '')}</span><h3>{name}</h3>
<span class="oca-muted oca-dt-company">{esc(r.get('Name') or '')}</span>
<span class="oca-dt-score" title="Day trade score 0-100: the move, volume, momentum, peak hours, setup, liquidity and catalysts for today's trade. The CIP score in the table below ranks how much a coin is in play.">
<small>day trade</small> {num(r.get('Day_Trade_Score')) or 0:.0f}</span></div>
<div class="oca-badges">{peak_badge}{badge(f"Collapse risk {str(r.get('Collapse_Risk', '')).lower()}",
                                         RISK_BADGE.get(r.get('Collapse_Risk'), ''))}</div>
<p class="oca-small">{' &middot; '.join(facts)}</p>
<div class="oca-dt-plan">
<div class="oca-dt-buy"><span>Start position</span><b>{price(buy1)}</b>
<span title="A deeper dip to add a chunk into, lowering your cost per coin - not averaging down a full position">Add (cost remediation)</span><b>{price(r.get('Add_Price'))}</b></div>
<div class="oca-dt-stop"><span>Stop / exit</span><b>{price(r.get('Stop_Exit'))}</b>
<span>Risk from blended cost {pct(r.get('Risk_From_Average_Pct'), 1)}</span></div>
<div class="oca-dt-sell"><span>Sell 25% at each</span><ol>{targets}</ol></div>
</div>
{price_svg(r)}
{style_html}
{window_html}
{warn_html}
<ul class="oca-dt-rules">{rules}</ul>
<p class="oca-small">Up to the peak {pct(r.get('Gain_To_Peak_Pct'), 0)} from the start position{
        f" &middot; reward / risk {rr:.1f}" if rr is not None else ''}{
        f" &middot; {esc(r.get('Reasons'))}" if r.get('Reasons') else ''}</p>
</article>"""


def render_daytrade(keep: list[dict], day, label: str, weekend: bool, flatten: str, ticker_base: str, now=None) -> str:
    heading = f"Day trade top {len(keep) or 10} for {day:%a %b} {day.day} ({label}{', weekend' if weekend else ''})"
    if not keep:
        return f'<h2 style="margin-top:22px">{esc(heading)}</h2><p class="oca-muted">No day trade setups scored high enough.</p>'
    cards = ''.join(_card(r, ticker_base) for r in keep)
    return f"""<h2 style="margin-top:22px">{esc(heading)}</h2>
<p class="oca-sub">The coins most likely to run in this trading day, best first. Crypto never closes, so the trading
day is the US Eastern calendar day and every position is closed by <b>{esc(flatten)} ET</b>. Each coin's
<b>entry window</b> is its own peak-activity hours, learned from the last 30 days of hourly volume and range: enter
inside it, not in the quiet hours when books are thin. Buy the start position, add a chunk at the add price only on
an uncertain bounce (never averaging down a full position), sell a quarter at each target up to the peak, and get
out at the stop, no exceptions. Levels come from each coin's own run-ups and dips on its recent busy days, measured
from the reference price; if it moves far before you enter, shift the levels by the same percentage.</p>
<p class="oca-small">How did earlier lists do? <a href="../validation/cip_validation_latest.inc.html">Validation</a>
replays each day's list on its real bars; <a href="../validation/cip_confidence.inc.html">confidence</a> sums up every
validated day.</p>
{render_summary(keep, day, now, flatten) if now is not None else ''}
<div class="oca-dt-grid">{cards}</div>"""


def heatmap_html(profile: pd.DataFrame, now_how: int | None = None, value: str = 'activity') -> str:
    """7 x 24 table, one teal cell per hour of the week (US Eastern), darker = busier than an average hour."""
    if profile is None or profile.empty or profile['n'].sum() == 0:
        return '<p class="oca-muted">Not enough hourly history for the peak-hours map yet.</p>'
    p = profile.set_index('how')
    hi = max(float(p[value].max()), 1.5)
    head = ''.join(f'<th scope="col">{h:02d}</th>' for h in range(24))
    rows = ''
    for d, day in enumerate(DAY_NAMES):
        cells = ''
        for h in range(24):
            how = d * 24 + h
            v = num(p.loc[how, value])
            alpha = 0.05 if v is None else max(0.05, min(1.0, (v - 0.5) / (hi - 0.5)))
            cls = ' class="oca-now"' if how == now_how else ''
            label = f"{day} {h:02d}:00 ET: {'n/a' if v is None else f'{v:.2f}x an average hour'}"
            cells += (f'<td{cls} style="background:rgba(15,139,141,{alpha:.2f})" title="{esc(label)}">'
                      f'{"" if v is None else f"{v:.1f}"}</td>')
        rows += f'<tr><th scope="row">{day}</th>{cells}</tr>'
    legend = ''.join(f'<i style="background:rgba(15,139,141,{a})"></i>' for a in (0.1, 0.35, 0.6, 0.85))
    return (f'<div class="oca-heat-wrap"><table class="oca-heat" aria-label="Peak-hours heatmap, US Eastern">'
            f'<thead><tr><th></th>{head}</tr></thead><tbody>{rows}</tbody></table>'
            f'<div class="oca-heat-legend">quiet {legend} busy &middot; outlined: this hour</div></div>')


def windows_table(windows: pd.DataFrame) -> str:
    if windows is None or windows.empty:
        return '<p class="oca-muted">No peak windows above the threshold.</p>'
    rows = ''.join(
        f"<tr><td>{esc(w['start'])}</td><td>{esc(w['end'])}</td><td class=\"oca-num\">{int(w['hours'])}h</td>"
        f"<td class=\"oca-num\">{num(w['activity']) or 0:.2f}x</td>"
        f"<td class=\"oca-num\">{pct((num(w['up_frac']) or 0), 0)}</td></tr>"
        for w in windows.head(10).to_dict(orient='records'))
    return (f'<div class="oca-table-wrap"><table class="oca-sum"><thead><tr><th>Starts (ET)</th><th>Ends</th>'
            f'<th class="oca-num">Length</th><th class="oca-num">Activity</th><th class="oca-num">Hours up</th>'
            f'</tr></thead><tbody>{rows}</tbody></table></div>')


def render_peak_hours(profile: pd.DataFrame, windows: pd.DataFrame, now_how: int, generated: str, coins: int) -> str:
    body = f"""<h2>Market peak hours</h2>
<p class="oca-sub">When crypto usually moves: the mean of the {coins} analyzed coins' hourly dollar volume and range for
every hour of the week over the last 30 days, against an average hour (1.0x). US Eastern time. Peak windows are runs
of hours at 1.2x or more. Updated {esc(generated)}.</p>
{heatmap_html(profile, now_how)}
<h2 style="margin-top:18px">Peak windows</h2>
{windows_table(windows)}"""
    return fragment('peak', body)


def render_gainers(frame: pd.DataFrame, window: str, generated: str, ticker_base: str = '') -> str:
    title = WINDOW_TITLES.get(window, 'Gainers')
    if frame is None or frame.empty:
        return fragment('gainers', f'<h2>{esc(title)}</h2>\n<p class="oca-muted">No gainers on the last run '
                                   f'({esc(generated)}).</p>')
    rows = [dict(r, Price=r.get('Price')) for r in frame.to_dict(orient='records')]
    scope = ('every Coinbase coin with $1M+ of 24 hour volume' if window == '24h'
             else 'the analyzed coins (the most active on Coinbase)')
    table = sortable_table(f'oca-cip-gainers-{window}', GAINER_TABLE, rows, 'Change', descending=True)
    body = (f'<h2>{esc(title)}</h2>\n<p class="oca-sub">The {len(rows)} coins up the most, biggest first, from {scope}. '
            f'A screen, not a buy list - no levels, no plan. Updated {esc(generated)}.</p>\n{table}\n{TABLE_SCRIPT}')
    return fragment('gainers', body)


def render_report(results: pd.DataFrame, generated: str, note: str, daytrades: list, day, label: str, weekend: bool,
                  flatten: str, market: dict, profile: pd.DataFrame, now_how: int, now=None, ticker_base: str = '') -> str:
    n_long = int((results['Action'] == 'LONG WATCH').sum()) if not results.empty else 0
    n_short = int((results['Action'] == 'SHORT WATCH').sum()) if not results.empty else 0
    ranked = results.sort_values(['CIP_Score', 'Product'], ascending=[False, True]) if not results.empty else results
    records = ranked.to_dict(orient='records')
    body = f"""{crumbs((TITLE, None))}
<h1>{esc(TITLE)}</h1>
<p class="oca-sub">Coins traders are watching now: far more volume than an average day, big moves, a wide range,
fresh Parabolic SAR and MACD signals, and their busiest hours starting. Crypto trades 24/7; the day trade top 10 below
is the list to trade. Updated {esc(generated)} ET &middot; {esc(note)}</p>
{regime(market, generated)}
<div class="oca-stats">{badge(f'{n_long} long watch', 'oca-buy')}{badge(f'{n_short} short watch', 'oca-short')}
{badge(f'{len(results)} analyzed', '')}</div>
{render_daytrade(daytrades, day, label, weekend, flatten, ticker_base, now)}
<h2 style="margin-top:22px">Market peak hours (US Eastern)</h2>
{heatmap_html(profile, now_how)}
<h2 style="margin-top:22px">Every analyzed coin</h2>
<p class="oca-small">Ranked by CIP score: how much a coin is in play. The day trade list above uses its own day trade
score, and leaves out coins it cannot plan safely, such as a fresh listing without enough busy days of history to
set the buy, stop and sell levels from.</p>
{sortable_table('oca-cip-all', ALL_COLUMNS, records, 'CIP_Score', detail=('Reasons', 'Signals'), empty='No coins.')}
<p class="oca-note">CIP score (0-100): activity up to 60 (24 hour volume against an average day 25, the bigger of the
24 hour move and twice the 4 hour move 15, hourly ATR as a % of price 10, the coin's peak hours now 10) plus the setup
in the coin's direction up to 40 (Parabolic SAR 10 and MACD 10 on hourly bars, full points for a flip or cross in the
last few hours; ADX trend strength 8; a break of the 7 day high or low 8; 24 hour dollar volume 4). Direction comes
from seven votes: SAR, MACD, EMA 9 vs 20, price vs the day's VWAP, RSI vs 50, +DI vs -DI and the 24 hour change.</p>
{TABLE_SCRIPT}"""
    return fragment('cip', body)
