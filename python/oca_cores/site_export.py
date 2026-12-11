# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The ocacore.com site export (12/04/2026, claude_code_docs OCA_OCACORE_SITE_EXPORT_HANDOFF_20261204.md): the public AI
trader cores' results in the shared `ocacore-site/1` file that https://ocacore.com/ draws on its home page strip and
the /crypto/ cores panel (websites tools/ocacore/SITE_EXPORT_CONTRACT.md has the format). oca_prod's
cpp/oca_cores/site_export.h twin, byte for byte (automate/tests/site_export_parity.py in oca_prod).

  python3 -m oca_cores.site_export [--data MAIN] [--out FILE] [--now EPOCH]

Reads each listed core's book (trading/coinbase/<book>/account.json, its day ledgers, hold_book.json for TAM / FAM),
the CIP trader report (screeners/cip/trader/cip_trader_trades.csv, cip_trader_days.csv, cip_trader.json) and an AI
core's agent/<day>/decisions.jsonl, costs.jsonl and decision files. Writes only $OCA_DATA/ocacore/oca_cores.json
(the main root; .tmp then rename). The list of cores is DEFAULT_CORES, or $OCA_DATA/etc/ocacore_site.json
{"cores": [...]} with the same fields. the owner's own core is never exported (PRIVATE_CORES): the owner's trades belong behind
the owner's User Login on the site.

Public file only: no exchange or order ids, keys, policy files, prompts, file paths or host names.
"""

from __future__ import annotations

import argparse
import csv
import datetime
import json
import os
import re
import sys
import time

from . import registry as R

try:
    from zoneinfo import ZoneInfo
except ImportError:  # pragma: no cover - Python < 3.9
    raise ImportError('oca_cores.site_export needs Python 3.9+ (zoneinfo)')

ET = ZoneInfo('America/New_York')
SCHEMA = 'ocacore-site/1'
OUT_DIR, OUT_FILE = 'ocacore', 'oca_cores.json'
# never public (owner 12/04: behind the owner's User Login; ask the owner before adding). OCA_PRIVATE_CORES (a comma
# list) replaces the default for one run, as the parity tests do.
PRIVATE_CORES = tuple(n.strip().lower() for n in os.environ.get('OCA_PRIVATE_CORES', 'personal').split(',') if n.strip())
PRODUCTION = '@production'      # a list entry's core: whichever core the registry has as production
MAX_CORES, MAX_DAYS, MAX_TRADES, MAX_TEXT = 12, 400, 50, 300
DUST = 1e-9
RUNNING_MIN = {'virtual': 15, 'paper': 15, 'live': 15, 'virtual_tam': 150, 'virtual_fam': 500}

# Rule based and AI traders side by side, as research (owner 12/09/2026, as on /options): the production rule based core's
# three books, then the one AI trader's. Each core shows under its code name (core.json "public_name", e.g. "mako"):
# the real core names stay private, and promoting another rule based core shows that core's code name.
DEFAULT_CORES = [
    {'key': 'cip_rules', 'core': PRODUCTION, 'book': 'cip', 'model': 'CIP', 'kind': 'rules',
     'label': 'CIP Rule Based Trader', 'link': '/crypto/cip/',
     'description': 'Fixed rules, no AI: trades the CIP top 10 coins with an entry, a stop and targets per coin, '
                    'flat by 23:55 ET every night.'},
    {'key': 'tam_rules', 'core': PRODUCTION, 'book': 'virtual_tam', 'model': 'TAM', 'kind': 'rules',
     'label': 'TAM Rule Based Trader', 'link': '/crypto/tam/',
     'description': 'Fixed rules, no AI: holds coins from the TAM swing list for days to weeks, with average-down '
                    'levels, sell points and a stop.'},
    {'key': 'fam_rules', 'core': PRODUCTION, 'book': 'virtual_fam', 'model': 'FAM', 'kind': 'rules',
     'label': 'FAM Rule Based Trader', 'link': '/crypto/fam/',
     'description': 'Fixed rules, no AI: holds coins from the FAM long-hold list for weeks to months, buying in the '
                    'accumulation zone, with sell points and sell warnings.'},
    {'key': 'cip_ai', 'core': 'claude_code_ai_trader', 'book': 'cip', 'model': 'CIP', 'kind': 'ai',
     'label': 'CIP AI Trader', 'link': '/crypto/cip/',
     'description': 'The AI trader plans its own day trades from the CIP picks around the clock: up to 5 entries with a '
                    'buy, a stop and a target, flat by 23:55 ET.'},
    {'key': 'tam_ai', 'core': 'claude_code_ai_trader', 'book': 'virtual_tam', 'model': 'TAM', 'kind': 'ai',
     'label': 'TAM AI Trader', 'link': '/crypto/tam/',
     'description': 'The AI trader holds coins from the TAM model for days to weeks, each with a stop and a target, '
                    'reviewed every hour.'},
    {'key': 'fam_ai', 'core': 'claude_code_ai_trader', 'book': 'virtual_fam', 'model': 'FAM', 'kind': 'ai',
     'label': 'FAM AI Trader', 'link': '/crypto/fam/',
     'description': 'The AI trader holds coins from the FAM model for weeks, each with a stop and a target, reviewed '
                    'every 4 hours.'},
]

# A core's public code name: core.json "public_name", 1-24 letters, digits, spaces, "_" or "-", starting with a letter or
# digit. Never a core's real name (no code name is published then). Twin: site_export.h code_name.
_CODE_NAME = re.compile(r'^[A-Za-z0-9][A-Za-z0-9 _-]{0,23}$')


def code_name(main, name, reg):
    try:
        v = R.manifest(main, name, reg).get('public_name')
    except R.CoreError:
        return ''
    if not isinstance(v, str) or not _CODE_NAME.match(v.strip()):
        return ''
    v = v.strip()
    if v.lower() in {n.lower() for n in reg['cores']} or v.lower() in PRIVATE_CORES:
        return ''
    return v


# ---- no AI model names in public (owner 12/08/2026: "on the OCA site we need to ensure the AI models are not named, from
# this point on only publicly publish one AI trader with a generic name") ----
# Every model or vendor name in a text becomes "AI" (then "AI AI" is folded); keys get the same in lower case. The site
# (websites php/ocacore_public_names.php) has its own guard too. Twins: site_export.h scrub_ai_text / scrub_ai_key.

_AI_NAMES = re.compile(
    r'(^|[^A-Za-z])(claude[-_ ]?code[-_ ]?ai|claude[-_ ]?code|claude|anthropic|gemini|openai|chat ?gpt|'
    r'gpt-?[0-9][a-z0-9.\-]*|sonnet|opus|haiku|fable|llama|mistral|grok|deepseek)([-_ .]?[0-9][a-z0-9.\-]*)?(?![A-Za-z])', re.I)
_AI_TWICE = re.compile(r'(^|[^A-Za-z])AI([ _-]+AI)+(?![A-Za-z])')
_AI_KEY_TWICE = re.compile(r'ai([_-]ai)+')


def scrub_ai_text(s):
    return _AI_TWICE.sub(r'\1AI', _AI_NAMES.sub(r'\1AI', s))


def scrub_ai_key(s):
    return _AI_KEY_TWICE.sub('ai', scrub_ai_text(s).lower())


def scrub_ai(v):
    """Every string value (not the dict keys: those are the contract's names)."""
    if isinstance(v, str):
        return scrub_ai_text(v)
    if isinstance(v, list):
        return [scrub_ai(x) for x in v]
    if isinstance(v, dict):
        return {k: scrub_ai(x) for k, x in v.items()}
    return v


# ---- small helpers (each has a twin in site_export.h) ----

def _num(v):
    """A JSON number as float, else None (bools are not numbers)."""
    if isinstance(v, bool) or not isinstance(v, (int, float)):
        return None
    v = float(v)
    return v if v == v else None


def _csv_num(v):
    try:
        x = float(v)
    except (TypeError, ValueError):
        return None
    return x if x == x else None


def _read_json(path):
    try:
        with open(path, encoding='utf-8') as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def _read_jsonl(path):
    out = []
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            text = f.read()
    except OSError:
        return out
    for line in text.splitlines():
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if isinstance(r, dict):
            out.append(r)
    return out


def _read_csv(path):
    try:
        with open(path, newline='', encoding='utf-8') as f:
            return list(csv.DictReader(f))
    except OSError:
        return []


def _text(s, limit=MAX_TEXT):
    """One line of public text, at most limit characters (cut at a space, with ...)."""
    s = ' '.join(x for x in re.split(r'[ \t\n\r\f\v]+', str(s or '')) if x)     # ASCII white space (the C++ twin's)
    if len(s) <= limit:
        return s
    cut = s[:limit - 3]
    sp = cut.rfind(' ')
    if sp >= limit // 2:
        cut = cut[:sp]
    return cut.rstrip(' ,;:.') + '...'


def _secs(et_text):
    """'2026-12-04T15:59:25' (US Eastern) -> Unix seconds, or None."""
    try:
        d = datetime.datetime.strptime(str(et_text)[:19].replace(' ', 'T'), '%Y-%m-%dT%H:%M:%S')
    except ValueError:
        return None
    return int(d.replace(tzinfo=ET).timestamp())


def _iso(et_text):
    """An ET time as the contract writes it ('2026-12-04T15:59:25'), or None."""
    return str(et_text)[:19].replace(' ', 'T') if _secs(et_text) is not None else None


def _day_list(first, last):
    """Every calendar day from first to last (YYYY-MM-DD), both included."""
    out = []
    try:
        d = datetime.date.fromisoformat(first)
        end = datetime.date.fromisoformat(last)
    except ValueError:
        return out
    while d <= end:
        out.append(d.isoformat())
        d += datetime.timedelta(days=1)
    return out


def _ledger_days(folder):
    try:
        names = os.listdir(folder)
    except OSError:
        return []
    return sorted(n[:10] for n in names if len(n) == 16 and n.endswith('.jsonl') and n[4] == '-' and n[7] == '-')


# ---- the AI agent's decisions and cost ----

def decisions(root, days, point, model=None):
    """[(time, [items])] of the applied agent decisions of the days, oldest first: a trade_plan's entries or a
    hold_plan's holds for model, each {product, stop, target, reason} from the decision file (else its log row)."""
    out = []
    for day in sorted(set(days)):
        folder = os.path.join(root, 'agent', day)
        for r in _read_jsonl(os.path.join(folder, 'decisions.jsonl')):
            if r.get('point') != point or r.get('status') != 'applied' or not isinstance(r.get('time'), str):
                continue
            if model is not None and r.get('model') != model:
                continue
            key = 'holds' if point == 'hold_plan' else 'entries'
            items = None
            name = r.get('decision')
            if isinstance(name, str) and name and '/' not in name and not name.startswith('.'):
                d = _read_json(os.path.join(folder, name))
                if isinstance(d, dict) and isinstance(d.get(key), list):
                    items = d[key]
            if items is None:
                items = r.get(key) if isinstance(r.get(key), list) else []
            out.append((r['time'], [x for x in items if isinstance(x, dict) and isinstance(x.get('product'), str)]))
    out.sort(key=lambda x: x[0])
    return out


def plan_for(decs, product, before=None):
    """The newest decision item for product at or before the ET time `before` (None: the newest), or None."""
    best = None
    for t, items in decs:
        if before is not None and t[:19] > before[:19]:
            break
        for x in items:
            if x['product'] == product:
                best = x
    return best


def ai_cost(root, book):
    """The AI agent's cost in dollars for one book of a core: the hold_plan runs of its model for TAM / FAM, every
    other run for CIP (a hold_plan run that cannot be matched to its model counts for CIP, so the books add up to the
    scoreboard's ai_cost)."""
    base = os.path.join(root, 'agent')
    try:
        names = sorted(os.listdir(base))
    except OSError:
        return 0.0
    want = book[len('virtual_'):] if book.startswith('virtual_') else None
    total = 0.0
    for day in names:
        folder = os.path.join(base, day)
        if len(day) != 10 or not os.path.isfile(os.path.join(folder, 'costs.jsonl')):
            continue
        models = {}
        for r in _read_jsonl(os.path.join(folder, 'decisions.jsonl')):
            if r.get('point') == 'hold_plan' and isinstance(r.get('time'), str) and isinstance(r.get('model'), str):
                models[r['time']] = r['model']
        for r in _read_jsonl(os.path.join(folder, 'costs.jsonl')):
            v = _num(r.get('cost_usd'))
            if v is None:
                continue
            m = models.get(r.get('time')) if r.get('point') == 'hold_plan' else None
            if m == want:
                total += v
    return total


# ---- the ledgers ----

def fills(records):
    """{client order id: {product, side, purpose, plan, why, qty, price, first, last}} of one day ledger's orders
    with a fill (the last status of each order; first / last = the times of its first and last fill)."""
    orders, out = {}, {}
    for r in records:
        ev = r.get('event')
        if ev == 'placed' and isinstance(r.get('intent'), dict):
            it = r['intent']
            coid = it.get('client_order_id')
            if isinstance(coid, str):
                orders[coid] = {'product': it.get('product'), 'side': it.get('side'), 'purpose': it.get('purpose'),
                                'plan': r.get('plan'), 'why': r.get('why')}
        elif ev == 'status' and isinstance(r.get('client_order_id'), str):
            coid = r['client_order_id']
            q, p = _num(r.get('filled_qty')), _num(r.get('filled_price'))
            if not q or q <= 0 or p is None:
                continue
            o = out.get(coid)
            if o is None:
                base = orders.get(coid) or {'product': r.get('product'), 'side': None, 'purpose': None, 'plan': None,
                                            'why': None}
                o = out[coid] = dict(base, qty=0.0, price=p, first=r.get('time'), last=r.get('time'))
            if q > o['qty']:
                o['last'] = r.get('time')
            o['qty'], o['price'] = q, p
    return out


def account(folder):
    a = _read_json(os.path.join(folder, 'account.json'))
    return a if isinstance(a, dict) else None


def last_price(acct, product):
    last = acct.get('last') if isinstance(acct.get('last'), dict) else {}
    x = last.get(product)
    p = _num(x.get('price')) if isinstance(x, dict) else None
    return p if p and p > 0 else None


def held(acct):
    """[(product, qty)] of the spot positions over dust, by product."""
    out = []
    pos = acct.get('positions') if isinstance(acct.get('positions'), dict) else {}
    for k in sorted(pos):
        q = _num(pos[k])
        if q is not None and abs(q) >= DUST:
            out.append((k, q))
    return out


def running_now(folder, book, now):
    """True when the book's newest ledger line is recent (the trader cycles every minute, TAM every hour, FAM every
    4 hours)."""
    days = _ledger_days(folder)
    if not days:
        return False
    recs = _read_jsonl(os.path.join(folder, days[-1] + '.jsonl'))
    t = _secs(recs[-1].get('time')) if recs else None
    return t is not None and now - t <= 60 * RUNNING_MIN.get(book, 15)


def drawdown(start, values):
    """The largest peak-to-trough drop of start, values... in dollars (positive)."""
    peak, worst = start, 0.0
    for v in values:
        peak = max(peak, v)
        worst = max(worst, peak - v)
    return worst


def exit_text(exits):
    """The trader report's Exits ('T1, T2, stop', 'flatten') in words."""
    out = []
    for part in str(exits or '').split(','):
        p = part.strip()
        if not p:
            continue
        w = '23:55 flatten' if p == 'flatten' else 'target ' + p[1:] if p[:1] == 'T' and p[1:].isdigit() else p
        if w not in out:
            out.append(w)
    return ', '.join(out)


def entry_reason(records, product, before):
    """The CIP read behind a rules entry: the newest entry_mode line for the coin at or before `before`."""
    best = None
    for r in records:
        if r.get('event') == 'entry_mode' and r.get('product') == product and isinstance(r.get('time'), str):
            if before is None or r['time'][:19] <= before[:19]:
                best = r
    if best is None:
        return ''
    reads = best.get('reads') if isinstance(best.get('reads'), dict) else {}
    parts = []
    if reads.get('Entry_Style'):
        parts.append('CIP %s entry' % str(reads['Entry_Style']).lower())
    if _num(reads.get('Day_Trade_Score')) is not None:
        parts.append('day trade score %s' % _fmt(reads['Day_Trade_Score']))
    for k, w in (('Daily_Trend', 'daily trend'), ('Intraday_Trend', 'intraday trend'), ('Collapse_Risk', 'collapse risk')):
        if isinstance(reads.get(k), str) and reads[k]:
            parts.append('%s %s' % (w, reads[k].lower()))
    return ', '.join(parts)


def _fmt(v):
    """A number as Python's repr writes it (12.0 -> 12, 42.8 -> 42.8)."""
    v = float(v)
    return str(int(v)) if v == int(v) and abs(v) < 1e15 else repr(v)


def entry_levels(records, product):
    """(stop, [targets]) of a rules position: today's newest entry_mode levels, then any stop_moved."""
    stop, targets = None, []
    for r in records:
        if r.get('product') != product:
            continue
        if r.get('event') == 'entry_mode' and isinstance(r.get('levels'), dict):
            lv = r['levels']
            stop = _num(lv.get('Stop_Exit'))
            targets = []
            for k in ('Sell_Target_1', 'Sell_Target_2', 'Sell_Target_3', 'Sell_Target_4'):
                v = _num(lv.get(k))
                if v is not None and v not in targets:
                    targets.append(v)
        elif r.get('event') == 'stop_moved' and _num(r.get('stop_price')) is not None:
            stop = _num(r.get('stop_price'))
    return stop, targets


# ---- one core ----

def _score(start, equity, unrealized, closed, entries, fees, day_values, cost):
    wins = sum(1 for t in closed if t['pnl'] > 0)
    losses = len(closed) - wins
    pnl = equity - start
    prev = day_values[-1] if day_values else start
    s = {'equity': _m(equity), 'pnl': _m(pnl), 'realized': _m(pnl - unrealized),
         'unrealized': _m(unrealized), 'today_pnl': _m(equity - prev),
         'win_rate': round(100.0 * wins / len(closed), 1) + 0.0 if closed else None,
         'wins': wins, 'losses': losses, 'closes': len(closed), 'entries': entries,
         'max_drawdown': _m(drawdown(start, day_values + [equity])), 'fees': _m(fees)}
    if cost is not None:
        s['ai_cost'] = _m(cost)
        s['net_after_ai'] = _m(pnl - cost)
    return s


def _fill_days(points, today):
    """points {day: {equity, pnl, trades}} -> one point per calendar day from the first through yesterday (a missing
    day keeps the day before's equity), at most MAX_DAYS, oldest first."""
    if not points:
        return []
    first = min(points)
    yesterday = (datetime.date.fromisoformat(today) - datetime.timedelta(days=1)).isoformat()
    out, prev = [], None
    for d in _day_list(first, yesterday):
        p = points.get(d)
        if p is None:
            if prev is None:
                continue
            p = {'equity': prev, 'pnl': 0.0, 'trades': 0}
        prev = p['equity']
        out.append({'date': d, 'equity': _m(p['equity']), 'pnl': _m(p['pnl']), 'trades': p['trades']})
    return out[-MAX_DAYS:]


def cip_core(root, spec, now, today, cost_on):
    rep = os.path.join(root, 'screeners', 'cip', 'trader')
    head = _read_json(os.path.join(rep, 'cip_trader.json'))
    mode = head.get('mode') if isinstance(head, dict) and isinstance(head.get('mode'), str) else 'virtual'
    folder = os.path.join(root, 'trading', 'coinbase', mode)
    acct = account(folder)
    if acct is None:
        return None
    start = _num(acct.get('start_cash')) or 0.0
    cash = _num(acct.get('cash')) or 0.0
    ai = spec.get('kind') == 'ai'
    decs_cache = {}

    def decs(days):
        k = tuple(days)
        if k not in decs_cache:
            decs_cache[k] = decisions(root, days, 'trade_plan')
        return decs_cache[k]

    def prev_day(d):
        return (datetime.date.fromisoformat(d) - datetime.timedelta(days=1)).isoformat()

    # days: start cash + the report's cumulative net (the book is flat every night)
    points = {}
    for r in _read_csv(os.path.join(rep, 'cip_trader_days.csv')):
        d = (r.get('Day') or '').strip()
        cum = _csv_num(r.get('Cumulative'))
        if len(d) != 10 or d >= today or cum is None:
            continue
        points[d] = {'equity': start + cum, 'pnl': _csv_num(r.get('Net')) or 0.0, 'trades': int(_csv_num(r.get('Trades')) or 0)}
    days = _fill_days(points, today)

    # trades: the report's closed round trips, with their times and size from the day's ledger
    rows = _read_csv(os.path.join(rep, 'cip_trader_trades.csv'))
    ledgers = {}
    closed, fees, entries = [], 0.0, 0
    for r in rows:
        d, product = (r.get('Day') or '').strip(), (r.get('Product') or '').strip()
        if len(d) != 10 or not product:
            continue
        entries += 1
        fees += _csv_num(r.get('Fees')) or 0.0
        if (r.get('Result') or '') == 'Open':
            continue
        if d not in ledgers:
            recs = _read_jsonl(os.path.join(folder, d + '.jsonl'))
            ledgers[d] = (recs, fills(recs))
        recs, fl = ledgers[d]
        buys = [f for f in fl.values() if f['product'] == product and f['side'] == 'BUY']
        sells = [f for f in fl.values() if f['product'] == product and f['side'] == 'SELL']
        opened = min((f['first'] for f in buys if isinstance(f['first'], str)), default=None)
        closed_at = max((f['last'] for f in sells if isinstance(f['last'], str)), default=None)
        qty = sum(f['qty'] for f in buys)
        reason = ''
        if ai:
            p = plan_for(decs([prev_day(d), d]), product, opened)
            reason = p.get('reason') if p and isinstance(p.get('reason'), str) else ''
        if not reason:
            reason = entry_reason(recs, product, opened)
        net, pct = _csv_num(r.get('Net')) or 0.0, _csv_num(r.get('Net_Pct'))
        closed.append({'symbol': product, 'side': 'long', 'qty': round(qty, 8),
                       'entry': _r8(_csv_num(r.get('Avg_Buy'))), 'exit': _r8(_csv_num(r.get('Avg_Sell'))),
                       'opened': _iso(opened) if opened else None, 'closed': _iso(closed_at) if closed_at else None,
                       'pnl': _m(net), 'pnl_pct': _m(100.0 * pct) if pct is not None else None,
                       'reason': _text(reason), 'exit_reason': exit_text(r.get('Exits'))})

    # open positions now (today's ledger: the average buy, the first fill, the levels)
    recs = _read_jsonl(os.path.join(folder, today + '.jsonl'))
    fl = fills(recs)
    positions, marked, unreal = [], 0.0, 0.0
    for product, q in held(acct):
        buys = [f for f in fl.values() if f['product'] == product and f['side'] == 'BUY']
        bq = sum(f['qty'] for f in buys)
        mark = last_price(acct, product)
        entry = sum(f['qty'] * f['price'] for f in buys) / bq if bq > 0 else mark
        if mark is None:
            mark = entry
        if mark is None:
            continue
        marked += q * mark
        u = q * (mark - entry)
        unreal += u
        opened = min((f['first'] for f in buys if isinstance(f['first'], str)), default=None)
        stop, targets = entry_levels(recs, product)
        if ai:
            p = plan_for(decs([prev_day(today), today]), product)
            if p:
                stop = _num(p.get('stop')) if _num(p.get('stop')) is not None else stop
                targets = [_num(p.get('target'))] if _num(p.get('target')) is not None else targets
        positions.append({'symbol': product, 'side': 'long', 'qty': round(q, 8), 'entry': _r8(entry), 'mark': _r8(mark),
                          'stop': _r8(stop), 'targets': [_r8(t) for t in targets[:5]], 'unrealized': _m(u),
                          'unrealized_pct': _m(100.0 * (mark / entry - 1)) if entry else None,
                          'opened': _iso(opened) if opened else None})
    equity = cash + marked
    return _core(spec, mode, acct, start, running_now(folder, mode, now),
                 _score(start, equity, unreal, closed, entries, fees, [d['equity'] for d in days],
                        cost_on(root, 'cip') if ai else None),
                 days, positions, closed)


def hold_core(root, spec, now, today, cost_on):
    book = spec['book']
    model = book[len('virtual_'):]
    folder = os.path.join(root, 'trading', 'coinbase', book)
    acct = account(folder)
    if acct is None:
        return None
    start = _num(acct.get('start_cash')) or 0.0
    cash = _num(acct.get('cash')) or 0.0
    ai = spec.get('kind') == 'ai'
    plans = _read_json(os.path.join(folder, 'hold_book.json'))
    plans = plans if isinstance(plans, dict) else {}

    # days: the last hold_ok of each day (cash + the held value)
    points, ldays = {}, _ledger_days(folder)
    exit_why = {}
    for d in ldays:
        recs = _read_jsonl(os.path.join(folder, d + '.jsonl'))
        n = 0
        for r in recs:
            if r.get('event') == 'placed':
                it = r.get('intent') if isinstance(r.get('intent'), dict) else {}
                if it.get('side') == 'SELL' and isinstance(r.get('plan'), str):
                    exit_why[r['plan']] = r.get('why') if isinstance(r.get('why'), str) else ''
                n += 1
            if d < today and r.get('event') == 'hold_ok':
                c, v = _num(r.get('cash')), _num(r.get('value'))
                if c is not None and v is not None:
                    points[d] = {'equity': c + v, 'pnl': 0.0, 'trades': 0}
        if d in points:
            points[d]['trades'] = n
    prev = start
    for d in sorted(points):
        points[d]['pnl'] = points[d]['equity'] - prev
        prev = points[d]['equity']
    days = _fill_days(points, today)

    decs = decisions(root, ldays[-3:] + [today] if ldays else [today], 'hold_plan', model) if ai else []
    closed, positions, fees, entries, marked, unreal = [], [], 0.0, 0, 0.0, 0.0
    for key in sorted(plans, key=lambda k: (str(plans[k].get('opened') or ''), k)):
        p = plans[key]
        if not isinstance(p, dict) or not isinstance(p.get('product'), str):
            continue
        bought, cost = _num(p.get('bought')) or 0.0, _num(p.get('cost')) or 0.0
        if bought <= 0:
            continue
        entries += 1
        fees += _num(p.get('fees')) or 0.0
        avg = cost / bought
        product = p['product']
        reason = ''
        if ai:
            opened_day = str(p.get('opened') or '')[:10]
            if len(opened_day) == 10:
                prevd = (datetime.date.fromisoformat(opened_day) - datetime.timedelta(days=1)).isoformat()
                x = plan_for(decisions(root, [prevd, opened_day], 'hold_plan', model), product, p.get('opened'))
                reason = x.get('reason') if x and isinstance(x.get('reason'), str) else ''
        if p.get('closed'):
            sold, proceeds = _num(p.get('sold')) or 0.0, _num(p.get('proceeds')) or 0.0
            pnl = proceeds - cost - (_num(p.get('fees')) or 0.0)
            closed.append({'symbol': product, 'side': 'long', 'qty': round(bought, 8), 'entry': _r8(avg),
                           'exit': _r8(proceeds / sold) if sold > 0 else None,
                           'opened': _iso(p.get('opened')), 'closed': _iso(p.get('closed')),
                           'pnl': _m(pnl), 'pnl_pct': _m(100.0 * pnl / cost) if cost else None,
                           'reason': _text(reason), 'exit_reason': _text(exit_why.get(key) or 'plan closed', 80)})
            continue
        q = _num(p.get('held')) or 0.0
        if q < DUST:
            continue
        mark = last_price(acct, product) or avg
        marked += q * mark
        u = q * (mark - avg)
        unreal += u
        x = plan_for(decs, product) if ai else None
        stop = _num(x.get('stop')) if x else None
        target = _num(x.get('target')) if x else None
        positions.append({'symbol': product, 'side': 'long', 'qty': round(q, 8), 'entry': _r8(avg), 'mark': _r8(mark),
                          'stop': _r8(stop), 'targets': [_r8(target)] if target is not None else [],
                          'unrealized': _m(u), 'unrealized_pct': _m(100.0 * (mark / avg - 1)) if avg else None,
                          'opened': _iso(p.get('opened'))})
    # a position the hold book does not list (should not happen): counted at its last price
    listed = {x['symbol'] for x in positions}
    for product, q in held(acct):
        if product not in listed:
            marked += q * (last_price(acct, product) or 0.0)
    closed.sort(key=lambda t: (t['closed'] or '', t['symbol']))
    equity = cash + marked
    return _core(spec, 'virtual', acct, start, running_now(folder, book, now),
                 _score(start, equity, unreal, closed, entries, fees, [d['equity'] for d in days],
                        cost_on(root, book) if ai else None),
                 days, positions, closed)


def _r8(v):
    return round(v, 8) + 0.0 if v is not None else None


def _m(v):
    """Dollars (and percents) to the cent, never -0.0."""
    return round(v, 2) + 0.0


def _core(spec, mode, acct, start, running, score, days, positions, closed):
    root_status = spec.get('_status') or ('active' if running else 'idle')
    c = {'key': spec['key'], 'label': _text(spec['label'], 60), 'model': spec.get('model'), 'kind': spec.get('kind'),
         'mode': mode if mode in ('virtual', 'paper', 'live') else 'virtual', 'status': root_status,
         'running': bool(running) and root_status == 'active', 'description': _text(spec.get('description')),
         'currency': 'USD', 'starting_cash': _m(start), 'started': _iso(acct.get('created')),
         'link': spec.get('link') or '/crypto/', 'score': score, 'days': days, 'positions': positions,
         'trades': closed[-MAX_TRADES:]}
    return c


# ---- the file ----

def core_list(main):
    """The cores to export: etc/ocacore_site.json {"cores": [...]} when it is there and valid, else DEFAULT_CORES."""
    d = _read_json(os.path.join(main, 'etc', 'ocacore_site.json'))
    if isinstance(d, dict) and isinstance(d.get('cores'), list):
        out = []
        for x in d['cores']:
            if isinstance(x, dict) and all(isinstance(x.get(k), str) and x[k] for k in ('key', 'core', 'book', 'label')):
                out.append({k: x.get(k) if isinstance(x.get(k), str) else None
                            for k in ('key', 'core', 'book', 'label', 'model', 'kind', 'link', 'description')})
        return out
    return [dict(x) for x in DEFAULT_CORES]


def build(main, now):
    reg = R.load_registry(main)
    prod = reg['production']
    today = datetime.datetime.fromtimestamp(now, ET).date().isoformat()
    cost_cache = {}

    def cost_on(root, book):
        if (root, book) not in cost_cache:
            cost_cache[(root, book)] = ai_cost(root, book)
        return cost_cache[(root, book)]

    cores, seen = [], set()
    ai_core = ''                # only one AI core is published (owner 12/08): the first AI entry's
    for spec in core_list(main):
        name = prod if spec['core'] == PRODUCTION else spec['core']
        key = scrub_ai_key(spec['key'])
        # a private core shows only when promoted to production and under its code name (owner 12/09/2026:
        # "if we move the owner to the prod rule based core tshark will appear on the website")
        private = name in PRIVATE_CORES and not (spec['core'] == PRODUCTION and name in reg['cores'] and code_name(main, name, reg))
        if (private or name not in reg['cores'] or key in seen or len(cores) >= MAX_CORES
                or not all(ch in 'abcdefghijklmnopqrstuvwxyz0123456789_-' for ch in key)):
            continue
        if spec.get('kind') == 'ai':
            if not ai_core:
                ai_core = name
            elif name != ai_core:
                continue
        root = R.core_root(main, name, reg)
        spec = dict(spec, key=key)
        if spec.get('kind') == 'ai':
            try:
                ag = R.manifest(main, name, reg).get('agent') or {}
            except R.CoreError:
                ag = {}
            if os.path.exists(os.path.join(root, 'agent', 'KILL')):
                spec['_status'] = 'stopped'
            elif not (isinstance(ag, dict) and ag.get('enabled') is True):
                spec['_status'] = 'paused'
        if spec['book'] == 'cip':
            c = cip_core(root, spec, now, today, cost_on)
        elif spec['book'] in ('virtual_tam', 'virtual_fam'):
            c = hold_core(root, spec, now, today, cost_on)
        else:
            c = None
        if c is not None:
            cn = code_name(main, name, reg)
            if cn:
                c['code_name'] = cn
            seen.add(key)
            cores.append(scrub_ai(c))
    return {'schema': SCHEMA, 'project': 'oca',
            'generated_utc': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime(now)), 'generated_epoch': int(now),
            'cores': cores}


def write(main, doc, out=None):
    path = out or os.path.join(main, OUT_DIR, OUT_FILE)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    tmp = path + '.tmp'
    with open(tmp, 'w', encoding='utf-8') as f:
        f.write(json.dumps(doc, indent=1) + '\n')
    os.replace(tmp, path)
    return path


def summary(doc):
    parts = []
    for c in doc['cores']:
        s = c['score']
        parts.append('%s %s equity %.2f pnl %.2f, %d closed, %d open%s' % (
            c['key'], c['mode'], s['equity'], s['pnl'], s['closes'], len(c['positions']),
            ', net after AI %.2f' % s['net_after_ai'] if 'net_after_ai' in s else ''))
    return 'ocacore site export: %d cores (%s)' % (len(doc['cores']), '; '.join(parts))


def main(argv=None):
    p = argparse.ArgumentParser(prog='site_export.py', description='The ocacore.com site export (oca_cores.json)')
    p.add_argument('--data', default='')
    p.add_argument('--out', default='')
    p.add_argument('--now', type=int, default=None)
    a = p.parse_args(argv)
    main_dir = os.path.abspath(a.data) if a.data else R.main_data_dir()
    now = a.now if a.now is not None else int(time.time())
    try:
        doc = build(main_dir, now)
    except R.CoreError as error:
        print('error: %s' % error, file=sys.stderr)
        return 1
    path = write(main_dir, doc, a.out or None)
    print('%s -> %s' % (summary(doc), os.path.basename(path)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
