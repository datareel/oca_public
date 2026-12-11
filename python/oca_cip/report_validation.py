# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
HTML for the CIP validation and confidence pages (include fragments for the website and stand-alone
pages for opening from disk). Styled by oca_cip.css.
"""

from __future__ import annotations

from .htmlkit import TABLE_SCRIPT, badge, crumbs, esc, fragment, money, num, pct, sortable_table

VALIDATION_TITLE = 'CIP validation'
VALIDATION_DESCRIPTION = "What the day trade top 10 and its 24 hour levels would have returned on the day's real bars"
CONFIDENCE_TITLE = 'CIP confidence'
CONFIDENCE_DESCRIPTION = 'Confidence in the CIP day trade model from its validated results, patterns learned and plans'
BACK = ('Coins in play', '../reports/cip_report.inc.html')

RESULT_TABLE = [
    ('DT_Rank', '#', 'int'), ('Product', 'Coin', 'ticker'), ('Day_Trade_Score', 'Score', 'int'),
    ('Collapse_Risk', 'Risk', 'badge'), ('Outcome', 'Outcome', 'badge'), ('Net_Pct', 'Net %', 'spct'),
    ('Net_Dollars', 'Net $', 'money'), ('Fees', 'Fees $', 'money'), ('Invested', 'Invested $', 'money'),
    ('Average_Entry', 'Avg entry', 'price'), ('Entry_Mode', 'Entry', 'text'), ('Exit_Mode', 'Exit mode', 'text'),
    ('Targets_Hit', 'Targets', 'int'), ('Max_Up_Pct', 'Max up', 'spct'), ('Max_Down_Pct', 'Max down', 'spct'),
    ('Exit_Reason', 'Exit', 'text'),
]
BLOCK_DAY_TABLE = [
    ('Block', 'Block (ET)', 'text'), ('taken', 'Trades', 'int'), ('wins', 'Wins', 'int'), ('win_rate', 'Win rate', 'pct'),
    ('net_pct', 'Net %', 'spct'), ('net_dollars', 'Net $', 'money'),
]
BLOCK_ROWS_TABLE = [
    ('Product', 'Coin', 'ticker'), ('Block', 'Block', 'text'), ('Peak', 'Peak hours', 'text'),
    ('Buy', 'Buy', 'price'), ('Sell_1', 'Sell 1', 'price'), ('Sell_2', 'Sell 2', 'price'), ('Stop', 'Stop', 'price'),
    ('Outcome', 'Outcome', 'badge'), ('Net_Pct', 'Net %', 'spct'), ('Exit_Reason', 'Exit', 'text'),
]


# The open website's copies (public=True; vendor data review 2026-11-04): results in % and counts only, never a buy /
# sell / stop / entry price or a dollar amount on a fixed size (they give the prices back).
PUBLIC_DROP = {'Net_Dollars', 'Fees', 'Invested', 'Average_Entry', 'net_dollars', 'Buy', 'Sell_1', 'Sell_2', 'Stop'}


def _public_cols(cols, public: bool):
    return [c for c in cols if not (public and c[0] in PUBLIC_DROP)]


def _hours(start, end) -> str:
    h = lambda x: '12a' if x % 24 == 0 else '12p' if x == 12 else f'{x % 12}{"a" if x < 12 else "p"}'  # noqa: E731
    return f'{h(int(start))}-{h(int(end))}'


def render_validation(day, rows: list[dict], total: dict, blocks: list[dict], block_totals: list[dict],
                      notional: float, list_time, generated: str, missing=None, public: bool = False) -> str:
    """One trading day's validation as an include fragment."""
    missing = missing or []
    net = num(total.get('net_dollars')) or 0
    cls = 'oca-up' if net > 0 else 'oca-down' if net < 0 else ''
    wr = pct(total.get('win_rate'), 0) if total.get('win_rate') is not None else '&ndash;'
    stats = (badge(f"{total.get('taken', 0)} of {total.get('picks', 0)} traded", '')
             + badge(f"{total.get('wins', 0)} wins", 'oca-buy') + badge(f"win rate {wr}", ''))
    made = f"{list_time:%a %b %d %H:%M} ET" if list_time else 'unknown'
    block_html = ''
    if blocks:
        block_totals = [dict(b, Block=f"{b['Block']} {_hours(b['Start'], b['End'])}") for b in block_totals]
        table_rows = [dict(b, Peak='yes' if b.get('In_Peak') else '') for b in blocks]
        block_html = f"""<h2 style="margin-top:22px">The 24 hour levels, block by block</h2>
<p class="oca-sub">Each pick's levels for every block of the day, replayed in that block: buy at the block's buy, sell half
at sell 1 and half at sell 2, exit at the stop, close at the block's end. Levels are shifted by the block's opening
price when the block started after the list was made. Coinbase fees included.</p>
{sortable_table('oca-val-blocks-sum', _public_cols(BLOCK_DAY_TABLE, public), block_totals, 'Block', descending=False, search=False,
                empty='No block trades.')}
<details class="oca-note" style="margin-top:10px"><summary>Every block trade</summary>
{sortable_table('oca-val-blocks', _public_cols(BLOCK_ROWS_TABLE, public), table_rows, 'Product', descending=False, search=True,
                empty='No block trades.')}
</details>"""
    body = f"""{crumbs(BACK, (VALIDATION_TITLE, None))}
<h1>{esc(VALIDATION_TITLE)} &mdash; {esc(str(day))}</h1>
<p class="oca-sub">What the day trade top 10 for {esc(str(day))} (the list made {esc(made)}) would have returned on the
day's real bars, trading {'a fixed size' if public else f'${notional:,.0f}'} per pick (half size on weekends) the way the Coinbase trader trades it:
enter only in the coin's peak hours on dips, in its entry mode (one buy, or thirds at the start position, the add price
and a flush level), sell in its exit mode (a quarter at each target, half at Targets 1 and 2, or all at Target 1) with
the stop moved to cost after the first or second target, exit at the stop, and flatten the rest at 23:55 ET. After
Coinbase fees{'' if public else f" ({money(total.get('fees') or 0)} on this day)"} and slippage. Updated {esc(generated)}</p>
<p class="oca-small"><a href="cip_confidence.inc.html">CIP confidence</a>: what every validated day so far says about
the model.</p>
<div class="oca-stats">{stats}
<span class="oca-dt-total {cls}">Net: {'' if public else money(net)} {pct(total.get('net_pct'), 1, signed=True)
                                                   if total.get('net_pct') is not None else ''}</span></div>
{sortable_table('oca-val', _public_cols(RESULT_TABLE, public), rows, 'DT_Rank', descending=False, search=False,
                empty='No validated trades for this day.', detail=None if public else ('Why', 'Why'))}
{f'<p class="oca-note">No bars for: {esc(", ".join(missing))}.</p>' if missing else ''}
{block_html}
<p class="oca-note">Net % is on the money actually invested; a pick trades only if the price dipped to the start
position inside its entry window ("No entry" means it never did). A bar that touches both the stop and a target
counts as the stop (pessimistic). An estimate from past 5 minute bars, not financial advice.</p>
{TABLE_SCRIPT}"""
    return fragment('validation', body)


def _rate_rows(rows: list[dict], label: str) -> list[dict]:
    return [{label: r['group'], 'Trades': r['taken'], 'Win rate': r['win_rate'], 'Avg win': r['avg_win'],
             'Avg loss': r['avg_loss']} for r in rows]


def _rate_table(table_id: str, label: str, rows: list[dict]) -> str:
    cols = [(label, label, 'text'), ('Trades', 'Trades', 'int'), ('Win rate', 'Win rate', 'pct'),
            ('Avg win', 'Avg win', 'spct'), ('Avg loss', 'Avg loss', 'spct')]
    return sortable_table(table_id, cols, _rate_rows(rows, label), 'Trades', search=False, empty='No data yet.')


def render_confidence(model: dict, generated: str) -> str:
    """The confidence model as an include fragment."""
    c, o = model['confidence'], model['overall']
    score = num(c['score']) or 0
    calib = [{'Score band': r['band'], 'Trades': r['taken'], 'Win rate': r['win_rate'], 'Avg result': r['expectancy']}
             for r in model['calibration']]
    calib_cols = [('Score band', 'Score band', 'text'), ('Trades', 'Trades', 'int'), ('Win rate', 'Win rate', 'pct'),
                  ('Avg result', 'Avg result', 'spct')]
    blocks = [{'Block': f"{b['group']} {_hours(b['start'], b['end'])}", 'Trades': b['taken'], 'Win rate': b['win_rate'],
               'Avg result': b['expectancy'], 'In peak': b['peak_win_rate'], 'Outside peak': b['off_win_rate']}
              for b in model['blocks']]
    block_cols = [('Block', 'Block (ET)', 'text'), ('Trades', 'Trades', 'int'), ('Win rate', 'Win rate', 'pct'),
                  ('Avg result', 'Avg result', 'spct'), ('In peak', 'Win rate in peak hours', 'pct'),
                  ('Outside peak', 'Outside peak hours', 'pct')]
    plans = ''.join(f'<li>{esc(p)}</li>' for p in model['plans'])
    span = (f" ({esc(str(model['first_day']))} to {esc(str(model['last_day']))})" if model['first_day'] else '')
    na = '&ndash;'
    pats = model['patterns']
    body = f"""{crumbs(BACK, (CONFIDENCE_TITLE, None))}
<section class="oca-hero">
<div>
<h1>{esc(CONFIDENCE_TITLE)}</h1>
<div class="oca-badges">{badge(c['label'], 'oca-buy' if score >= 45 else 'oca-warn' if score >= 20 else 'oca-sell', True)}</div>
<p class="oca-why">{esc(c['basis'])}. Over {model['days']} trading day(s){span}, {o['taken']} trades taken, win rate
{pct(o['win_rate'], 0) if o['win_rate'] is not None else na}, average result
{pct(o['expectancy'], 1, signed=True) if o['expectancy'] is not None else na} per trade.</p>
</div>
<div class="oca-hero-side">
<div class="oca-ring" style="--p:{score:.0f}" title="Confidence 0-100"><div><b>{score:.0f}</b><span>confidence</span></div></div>
<span class="oca-muted">Updated {esc(generated)}</span>
</div></section>
<div class="oca-grid" style="margin-top:16px">
<section class="oca-card"><h2>Overall</h2><dl class="oca-kv">
<dt>Trades taken</dt><dd>{o['taken']} of {o['picks']}</dd>
<dt>Win rate</dt><dd>{pct(o['win_rate'], 0) if o['win_rate'] is not None else na}</dd>
<dt>Average win</dt><dd>{pct(o['avg_win'], 1, signed=True) if o['avg_win'] is not None else na}</dd>
<dt>Average loss</dt><dd>{pct(o['avg_loss'], 1, signed=True) if o['avg_loss'] is not None else na}</dd>
<dt>Expectancy / trade</dt><dd>{pct(o['expectancy'], 2, signed=True) if o['expectancy'] is not None else na}</dd>
<dt>Average $ / trade</dt><dd>{money(o['avg_dollars'])}</dd>
<dt>Net $</dt><dd>{money(o['net_dollars'])}</dd>
</dl></section>
<section class="oca-card"><h2>Score calibration</h2>
<p class="oca-small">Does a higher day trade score really win more often?</p>
{sortable_table('oca-calib', calib_cols, calib, 'Score band', descending=False, search=False, empty='No data yet.')}
</section>
</div>
<h2 style="margin-top:22px">The 24 hour day, block by block</h2>
<p class="oca-sub">How each pick's levels for each block of the day did, and whether entering inside the coin's peak
hours helped.</p>
{sortable_table('oca-conf-blocks', block_cols, blocks, 'Block', descending=False, search=False, empty='No block results yet.')}
<h2 style="margin-top:22px">Patterns learned</h2>
<div class="oca-grid">
<section class="oca-card"><h2>By collapse risk</h2>{_rate_table('oca-pat-risk', 'Collapse risk', pats['collapse_risk'])}</section>
<section class="oca-card"><h2>Warning vs none</h2>{_rate_table('oca-pat-warn', 'Group', pats['warning'])}</section>
<section class="oca-card"><h2>Peak hours when listed</h2>{_rate_table('oca-pat-peak', 'Group', pats['peak'])}</section>
<section class="oca-card"><h2>Weekend vs weekday</h2>{_rate_table('oca-pat-wknd', 'Group', pats['weekend'])}</section>
<section class="oca-card"><h2>By entry style</h2>{_rate_table('oca-pat-style', 'Entry style', pats['entry_style'])}</section>
</div>
<p class="oca-small" style="margin-top:12px"><a href="cip_validation_latest.inc.html">The latest validated day</a>,
pick by pick.</p>
<section class="oca-card oca-wide" style="margin-top:16px"><h2>Plan to maximize gains and minimize losses</h2>
<ul class="oca-dt-rules">{plans}</ul></section>
<p class="oca-note">Rules based and explainable: every number comes from the recorded results of past day trade lists
{f"(the last {model['lookback_days']} trading days)" if model.get('lookback_days') else ''}. A higher day trade score
should win more often and the stop should cap the losses; the plans above say what the results suggest changing. Not
financial advice.</p>
{TABLE_SCRIPT}"""
    return fragment('confidence', body)
