# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The trader page: virtual (DEV) results from the ledgers, for the website (screeners/cip/trader).

  cip_trader.inc.html / cip_trader.html   account, equity curve, every day and every trade, what is open now
  cip_trader_trades.csv                   one row per coin per day (the round trip)
  cip_trader_days.csv                     one row per trading day
  cip_trader.json                         the headline numbers (the site's data status page)
"""

from __future__ import annotations

import os
import datetime
import json
from pathlib import Path

import pandas as pd

from oca_cip.htmlkit import (CSS_FILE, TABLE_SCRIPT, badge, crumbs, esc, fragment, money, pct, sortable_table,
                       standalone_page)
from oca_cip.storage import atomic_write_csv, atomic_write_text
from .ledger import Ledger
from .strategy import num

TITLE = 'CIP trader'
DESCRIPTION = 'The OCA Coinbase trader: virtual trading results of the CIP day trade top 10'
BACK = ('Coins in play', '../reports/cip_report.inc.html')
MODE_NAMES = {'virtual': 'Virtual trading', 'paper': 'Paper trading', 'live': 'Live'}

TRADE_TABLE = [
    ('Day', 'Day', 'date'), ('Product', 'Coin', 'ticker'), ('Entry', 'Entry', 'text'),
    ('Exit_Mode', 'Exit plan', 'text'),
    ('Result', 'Result', 'badge'), ('Net', 'Net $', 'money'), ('Net_Pct', 'Net %', 'spct'), ('Fees', 'Fees $', 'money'),
    ('Cost', 'Bought $', 'money'), ('Avg_Buy', 'Avg buy', 'price'), ('Avg_Sell', 'Avg sell', 'price'),
    ('Exits', 'Exits', 'text'),
]
DAY_TABLE = [
    ('Day', 'Day', 'date'), ('Trades', 'Trades', 'int'), ('Wins', 'Wins', 'int'), ('Win_Rate', 'Win rate', 'pct'),
    ('Net', 'Net $', 'money'), ('Fees', 'Fees $', 'money'), ('Cumulative', 'Cumulative $', 'money'),
    ('Note', 'Note', 'text'),
]
OPEN_TABLE = [
    ('Product', 'Coin', 'ticker'), ('What', 'Order', 'text'), ('Size', 'Coins', 'dec2'), ('Limit', 'Limit', 'price'),
    ('Stop', 'Stop', 'price'), ('Status', 'Status', 'text'),
]


def _exits(state, product: str) -> str:
    """'T1, T2, stop' from the filled sells of a coin."""
    out = []
    for o in state.orders.values():
        if o['product'] != product or o['side'] != 'SELL' or o['status'] != 'FILLED':
            continue
        if o['purpose'] == 'flatten':
            out.append('flatten')
        elif (o.get('filled_price') or 0) >= (o.get('limit_price') or 0) * (1 - 1e-9):
            out.append(f"T{o['leg'][1:]}")
        else:
            out.append('stop')
    return ', '.join(out)


def day_trades(day: datetime.date, ledger: Ledger, prices: dict | None = None) -> tuple[list[dict], dict]:
    """The round trips of one day's ledger and the day's totals."""
    state = ledger.state()
    trades = []
    for product, h in state.holdings.items():
        if h.bought <= 0:
            continue
        open_qty = h.qty
        last = (prices or {}).get(product) or h.avg_cost
        net = h.realized + open_qty * (last - h.avg_cost)
        trades.append({'Day': str(day), 'Product': product, 'Entry': state.entry_modes.get(product, ''),
                       'Exit_Mode': state.exit_modes.get(product, ''),
                       'Result': 'Open' if open_qty else 'Win' if net > 0 else 'Loss',
                       'Net': round(net, 2), 'Net_Pct': net / h.cost if h.cost else None, 'Fees': round(h.fees, 2),
                       'Cost': round(h.cost, 2), 'Avg_Buy': h.avg_cost,
                       'Avg_Sell': h.proceeds / h.sold if h.sold else None, 'Exits': _exits(state, product)})
    closed = [t for t in trades if t['Result'] != 'Open']
    wins = sum(1 for t in closed if t['Result'] == 'Win')
    kills = [r.get('reason') for r in ledger.records if r['event'] == 'kill']
    goal = next((r for r in reversed(ledger.records) if r['event'] == 'goal' and r.get('stop')), None)
    note = '; '.join(filter(None, [f"kill switch: {kills[-1]}" if kills else '',
                                   f"AGBRF: {goal['stop']}" if goal else '']))
    total = {'Day': str(day), 'Trades': len(trades), 'Wins': wins,
             'Win_Rate': wins / len(closed) if closed else None,
             'Net': round(sum(t['Net'] for t in trades), 2), 'Fees': round(sum(t['Fees'] for t in trades), 2),
             'Note': note}
    return trades, total


def collect(mode_dir: Path, today: datetime.date, prices: dict | None = None) -> tuple[list[dict], list[dict]]:
    """Every trade and every day of the ledgers in mode_dir, oldest first."""
    trades, days, cum = [], [], 0.0
    for path in sorted(Path(mode_dir).glob('*.jsonl')):
        try:
            day = datetime.date.fromisoformat(path.stem)
        except ValueError:
            continue
        t, total = day_trades(day, Ledger(path), prices if day == today else None)
        cum += total['Net']
        total['Cumulative'] = round(cum, 2)
        trades += t
        days.append(total)
    return trades, days


def first_cash(mode_dir: Path):
    """The account cash at the start of the first trading day in mode_dir (a live account's starting point)."""
    for path in sorted(Path(mode_dir).glob('*.jsonl')):
        r = next((r for r in Ledger(path).records if r['event'] == 'start_of_day'), None)
        if r is not None:
            return r.get('cash')
    return None


def equity_svg(days: list[dict], start_cash: float) -> str:
    """The account value at the end of each day (start cash + cumulative net)."""
    if len(days) < 2:
        return ''
    values = [start_cash] + [start_cash + d['Cumulative'] for d in days]
    labels = ['start'] + [d['Day'][5:] for d in days]
    w, h, left, right, top, bottom = 760, 220, 64, 12, 12, 28
    lo, hi = min(values), max(values)
    pad = max((hi - lo) * 0.1, start_cash * 0.002, 1.0)
    lo, hi = lo - pad, hi + pad
    x = lambda i: left + (w - left - right) * i / (len(values) - 1)   # noqa: E731
    y = lambda v: top + (h - top - bottom) * (hi - v) / (hi - lo)    # noqa: E731
    pts = ' '.join(f"{x(i):.1f},{y(v):.1f}" for i, v in enumerate(values))
    step = max(1, len(labels) // 8)
    anchor = lambda i: 'start' if i == 0 else 'end' if i == len(labels) - 1 else 'middle'   # noqa: E731
    ticks = ''.join(f'<text class="oca-pc-label" x="{x(i):.1f}" y="{h - 8}" text-anchor="{anchor(i)}">{esc(lab)}</text>'
                    for i, lab in enumerate(labels) if i % step == 0 or i == len(labels) - 1)
    grid = ''.join(f'<line class="oca-eq-grid" x1="{left}" x2="{w - right}" y1="{y(v):.1f}" y2="{y(v):.1f}"/>'
                   f'<text class="oca-pc-label" x="{left - 6}" y="{y(v) + 4:.1f}" text-anchor="end">{v:,.0f}</text>'
                   for v in (lo + (hi - lo) * k / 3 for k in range(4)))
    base = (f'<line class="oca-eq-start" x1="{left}" x2="{w - right}" y1="{y(start_cash):.1f}" '
            f'y2="{y(start_cash):.1f}"/>')
    return (f'<svg class="oca-pc oca-eq" viewBox="0 0 {w} {h}" role="img" aria-label="Account value by day">'
            f'{grid}{base}<polyline class="oca-pc-price" points="{pts}"/>{ticks}</svg>')


PUBLIC_TRADE_TABLE = [c for c in TRADE_TABLE if c[0] not in ('Cost', 'Avg_Buy', 'Avg_Sell', 'Exits', 'Entry')]


def render(mode: str, trades: list[dict], days: list[dict], status: dict, generated: str, public: bool = False) -> str:
    """The trader page as an include fragment. public: the open website's copy (vendor data review 2026-11-04): the
    account's own results, without order prices, costs, coins held or open orders."""
    closed = [t for t in trades if t['Result'] != 'Open']
    wins = sum(1 for t in closed if t['Result'] == 'Win')
    net = sum(d['Net'] for d in days)
    fees = sum(d['Fees'] for d in days)
    start_cash = num(status.get('start_cash')) or 0.0
    cls = 'oca-up' if net > 0 else 'oca-down' if net < 0 else ''
    kill = status.get('kill') or 'clear'
    na = '&ndash;'
    rows_open = status.get('open_orders') or []
    held = status.get('held') or {}
    stats = (badge(MODE_NAMES.get(mode, mode), 'oca-hold')
             + badge('Kill switch clear' if kill == 'clear' else f'Kill switch: {kill}',
                     'oca-buy' if kill == 'clear' else 'oca-sell'))
    win_rate = pct(wins / len(closed), 0) if closed else na
    body = f"""{crumbs(BACK, (TITLE, None))}
<section class="oca-hero">
<div>
<h1>{esc(TITLE)}: {esc(MODE_NAMES.get(mode, mode).lower())}</h1>
<div class="oca-badges">{stats}</div>
<p class="oca-why">The Coinbase trader takes the CIP day trade top 10 with the OSA SIP risk rules: entries only in
each coin's peak hours, bracket exits at the targets with a stop, everything sold by 23:55 ET, and the AGBRF goal
sets the risk per trade. {'Virtual trading: simulated fills on Coinbase 5 minute bars with the realistic fill model, Coinbase fees included; no real orders.' if mode == 'virtual' else ''}</p>
</div>
<div class="oca-hero-side">
<span class="oca-dt-total {cls}">Net {money(net)}</span>
<span class="oca-muted">Updated {esc(generated)}</span>
</div></section>
<div class="oca-grid" style="margin-top:16px">
<section class="oca-card"><h2>Account</h2><dl class="oca-kv">
<dt>Started with</dt><dd>{money(start_cash)}</dd>
<dt>Cash now</dt><dd>{money(status.get('cash'))}</dd>
<dt>Net since start</dt><dd>{money(net)} ({pct(net / start_cash, 2, signed=True) if start_cash else na})</dd>
<dt>Fees paid</dt><dd>{money(fees)}</dd>
<dt>Trades</dt><dd>{len(trades)} ({len(closed)} closed)</dd>
<dt>Win rate</dt><dd>{win_rate}</dd>
<dt>Trading days</dt><dd>{len(days)}</dd>
{_previous(status.get('previous'))}</dl></section>
<section class="oca-card"><h2>Today</h2><dl class="oca-kv">
<dt>Day P&amp;L</dt><dd>{money(status.get('day_pnl'))}</dd>
{'' if public else f"<dt>Holding</dt><dd>{esc(', '.join(held) or 'nothing')}</dd>"}
<dt>Open orders</dt><dd>{len(rows_open)}</dd>
</dl>
<p class="oca-small">{esc(status.get('goal') or '')}</p></section>
</div>
{f'<section class="oca-card oca-wide" style="margin-top:16px"><h2>Account value</h2>{equity_svg(days, start_cash)}</section>' if len(days) >= 2 else ''}
{'' if public else f'''<h2 style="margin-top:22px">Open now</h2>
{sortable_table('oca-trader-open', OPEN_TABLE, rows_open, 'Product', descending=False, search=False, empty='No open orders.')}'''}
<h2 style="margin-top:22px">Day by day</h2>
{sortable_table('oca-trader-days', DAY_TABLE, list(reversed(days)), 'Day', search=False, empty='No trading days yet.')}
<h2 style="margin-top:22px">Every trade</h2>
{sortable_table('oca-trader-trades', PUBLIC_TRADE_TABLE if public else TRADE_TABLE, list(reversed(trades)), 'Day', search=True, empty='No trades yet.')}
<p class="oca-note">Virtual fills are pessimistic: an order fills only on a closed 5 minute bar after it was placed; a
bar that touches both the stop and the target counts as the stop; stops and the flatten pay the taker fee and
slippage, resting limits the maker fee. Net is after fees. Rules based automation from public market data, not
financial advice.</p>
{TABLE_SCRIPT}"""
    return fragment('trader', body)


def _previous(prev) -> str:
    """The run before the last reset of the virtual account (archived with its ledgers)."""
    if not prev:
        return ''
    days = f"{prev.get('first_day')} to {prev.get('last_day')}, " if prev.get('first_day') else ''
    return (f"<dt>Earlier run</dt><dd>{days}{money(prev.get('start_cash'))} to {money(prev.get('equity'))}: "
            f"{prev.get('trades') or 0} trades, net {money(prev.get('net'))} (archived)</dd>\n")


def open_rows(status: dict) -> list[dict]:
    return [{'Product': p, 'What': f"{leg} {side.lower()} {otype.lower()}", 'Size': size, 'Limit': limit, 'Stop': stop,
             'Status': st} for p, leg, side, otype, size, limit, stop, st in status.get('open_orders') or []]


def write(report_dir: Path, mode: str, mode_dir: Path, today: datetime.date, status: dict, prices: dict,
          generated: str) -> dict:
    """Writes every trader page file. Returns the headline numbers."""
    trades, days = collect(mode_dir, today, prices)
    status = {**status, 'open_orders': open_rows(status)}
    html = render(mode, trades, days, status, generated)
    report_dir.mkdir(parents=True, exist_ok=True)
    atomic_write_text(report_dir / 'cip_trader.inc.html', html)
    if os.environ.get('OCA_PUBLIC_FRAGMENTS', 'on').strip().lower() not in ('off', '0', 'no', 'false'):
        atomic_write_text(report_dir / 'cip_trader_public.inc.html',    # the open website's copy (vendor data review)
                          render(mode, trades, days, status, generated, public=True))
    atomic_write_text(report_dir / 'cip_trader.html', standalone_page(TITLE, html, f"../css/{CSS_FILE}", DESCRIPTION))
    atomic_write_csv(pd.DataFrame(trades, columns=[k for k, _, _ in TRADE_TABLE]), report_dir / 'cip_trader_trades.csv')
    atomic_write_csv(pd.DataFrame(days, columns=[k for k, _, _ in DAY_TABLE]), report_dir / 'cip_trader_days.csv')
    closed = [t for t in trades if t['Result'] != 'Open']
    head = {'mode': mode, 'generated': generated, 'days': len(days), 'trades': len(trades),
            'wins': sum(1 for t in closed if t['Result'] == 'Win'), 'closed': len(closed),
            'net': round(sum(d['Net'] for d in days), 2), 'fees': round(sum(d['Fees'] for d in days), 2),
            'kill': status.get('kill'), 'start_cash': status.get('start_cash')}
    atomic_write_text(report_dir / 'cip_trader.json', json.dumps(head, indent=1) + '\n')
    return head
