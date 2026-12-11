# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The nightly core scoreboard (owner 11/23-24: run cores with different strategies, see every day how each does in the
current market, and adjust the PROD core; OSA's plan C4). oca_prod's cpp/oca_cores scoreboard.h twin.

For every core of the registry (the production core first, then by name) it reads the core's trader days
(screeners/cip/trader/cip_trader_days.csv: Day, Trades, Wins, Net, Fees) and the market regime of each day
(var/oca_market/regime_history.jsonl of the main root), and sums, overall, over the last 10 and 20 days and over the
days in the current regime: days, trades, wins, win_rate, net, fees, expectancy (net per trade) and the worst
drawdown of the cumulative net. A core that is not production is a promote candidate when it has 30 or more trades
in the current regime and a better expectancy there than production (production needs a trade too).

Output: $OCA_DATA/var/oca_scoreboard/scoreboard.json (main root) and one summary line. Read only otherwise; promotion
stays the owner's call (oca_cores promote).
"""

from __future__ import annotations

import csv
import json
import os

from . import registry as R

MIN_TRADES = 30


def _num(v):
    try:
        x = float(v)
    except (TypeError, ValueError):
        return 0.0
    return x if x == x else 0.0


def read_days(root) -> list:
    """[{'day', 'trades', 'wins', 'net', 'fees'}] of a core root, by day ([] when missing)."""
    path = os.path.join(root, 'screeners', 'cip', 'trader', 'cip_trader_days.csv')
    try:
        with open(path, newline='') as f:
            rows = list(csv.DictReader(f))
    except OSError:
        return []
    out = []
    for r in rows:
        day = (r.get('Day') or '').strip()
        if len(day) != 10:
            continue
        out.append({'day': day, 'trades': int(_num(r.get('Trades'))), 'wins': int(_num(r.get('Wins'))),
                    'net': _num(r.get('Net')), 'fees': _num(r.get('Fees'))})
    return sorted(out, key=lambda d: d['day'])


def ai_costs(root) -> dict:
    """{day: the AI agent's cost that day} from cores/<core>/agent/<day>/costs.jsonl (11/25: an AI core has to pay
    for itself)."""
    out = {}
    base = os.path.join(root, 'agent')
    if not os.path.isdir(base):
        return out
    for day in sorted(os.listdir(base)):
        p = os.path.join(base, day, 'costs.jsonl')
        if len(day) != 10 or not os.path.isfile(p):
            continue
        total = 0.0
        for line in open(p, encoding='utf-8', errors='replace').read().splitlines():
            try:
                v = json.loads(line).get('cost_usd')
            except (ValueError, AttributeError):
                continue
            if isinstance(v, (int, float)) and not isinstance(v, bool):
                total += float(v)
        out[day] = total
    return out


def net_negative_run(days: list, costs: dict) -> int:
    """Cost days in a row, newest first, where the day's net was under its AI cost."""
    n = 0
    for d in reversed(days):
        c = costs.get(d['day'], 0.0)
        if c <= 0:
            continue
        if d['net'] < c:
            n += 1
        else:
            break
    return n


def regime_days(main) -> list:
    out = []
    try:
        lines = open(os.path.join(main, 'var', 'oca_market', 'regime_history.jsonl'), encoding='utf-8').read().splitlines()
    except OSError:
        return out
    for line in lines:
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if isinstance(r, dict) and isinstance(r.get('last_date'), str) and isinstance(r.get('state'), str):
            out.append((r['last_date'], r['state']))
    return out


def regime_on(day, days):
    best = None
    for d, s in days:
        if d <= day:
            best = s
    return best


def stats(days: list, costs: dict | None = None) -> dict:
    costs = costs or {}
    trades = sum(d['trades'] for d in days)
    wins = sum(d['wins'] for d in days)
    net = round(sum((d['net'] for d in days), 0.0), 2)
    fees = round(sum((d['fees'] for d in days), 0.0), 2)
    cum = peak = worst = 0.0
    for d in days:
        cum += d['net']
        peak = max(peak, cum)
        worst = min(worst, cum - peak)
    return {'days': len(days), 'trades': trades, 'wins': wins,
            'win_rate': round(wins / trades, 4) if trades else None, 'net': net, 'fees': fees,
            'expectancy': round(net / trades, 2) if trades else None, 'max_drawdown': round(worst, 2),
            'ai_cost': round(sum((costs.get(d['day'], 0.0) for d in days), 0.0), 2),
            'net_after_ai': round(net - sum((costs.get(d['day'], 0.0) for d in days), 0.0), 2)}


def build(main, current=None) -> dict:
    reg = R.load_registry(main)
    prod = reg['production']
    rdays = regime_days(main)
    if current is None:
        try:
            current = json.load(open(os.path.join(main, 'var', 'oca_market', 'regime.json'), encoding='utf-8')).get('state')
        except (OSError, ValueError, AttributeError):
            current = None
    cores = []
    for name in [prod] + sorted(n for n in reg['cores'] if n != prod):
        root = R.core_root(main, name, reg)
        days = read_days(root)
        costs = ai_costs(root)
        in_regime = [d for d in days if current is not None and regime_on(d['day'], rdays) == current]
        c = {'core': name, 'production': name == prod, 'all': stats(days, costs), 'last10': stats(days[-10:], costs),
             'last20': stats(days[-20:], costs), 'regime': stats(in_regime, costs)}
        try:
            ag = (R.manifest(main, name, reg).get('agent') or {})
        except R.CoreError:
            ag = {}
        limit = ag.get('kill_if_net_negative_days')
        run = net_negative_run(days, costs)
        c['ai_negative_days'] = run
        c['auto_kill'] = bool(isinstance(limit, int) and not isinstance(limit, bool) and limit > 0 and run >= limit)
        cores.append(c)
    pe = cores[0]['regime']['expectancy']
    for c in cores:
        e = c['regime']['expectancy']
        c['promote_candidate'] = (not c['production'] and c['regime']['trades'] >= MIN_TRADES and e is not None
                                  and pe is not None and e > pe)
    return {'regime': current, 'min_trades': MIN_TRADES, 'cores': cores}


def summary(board) -> str:
    parts = []
    for c in board['cores']:
        a = c['all']
        ai = ' (AI cost %.2f, net after %.2f)' % (a['ai_cost'], a['net_after_ai']) if a['ai_cost'] else ''
        parts.append('%s%s %d trades, net %.2f%s%s%s' % (c['core'], ' (PROD)' if c['production'] else '', a['trades'],
                                                         a['net'], ai, ', PROMOTE?' if c['promote_candidate'] else '',
                                                         ', AUTO-KILLED' if c['auto_kill'] else ''))
    return 'OCA cores (%s): %s' % (board['regime'] or 'no regime', '; '.join(parts))


def apply_kills(main, board) -> list:
    """Writes cores/<core>/agent/KILL for each auto_kill core without one (the agent stops; its held positions keep
    their stops and targets). Returns the names killed now."""
    reg = R.load_registry(main)
    out = []
    for c in board['cores']:
        if not c['auto_kill']:
            continue
        p = os.path.join(R.core_root(main, c['core'], reg), 'agent', 'KILL')
        if os.path.exists(p):
            continue
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, 'w') as f:
            f.write('auto-kill: %d cost days in a row with the net under the AI cost (scoreboard)\n' % c['ai_negative_days'])
        out.append(c['core'])
    return out


def write(main, board) -> str:
    d = os.path.join(main, 'var', 'oca_scoreboard')
    os.makedirs(d, exist_ok=True)
    path = os.path.join(d, 'scoreboard.json')
    tmp = path + '.tmp'
    with open(tmp, 'w') as f:
        f.write(json.dumps(board, indent=1) + '\n')
    os.replace(tmp, path)
    return path


# books (11/30, the profit push): every trading book of every core marked to market, so the shorts and the TAM / FAM
# holds count next to CIP: equity = cash + each spot / hold position at its account's last price (a futures position
# open at the time counts at its entry: the shorts flatten every night); net = equity - start_cash, then the AI cost.
# Its own file, var/oca_scoreboard/books.json, so scoreboard.json stays as it was (scoreboard --books).
BOOKS = ('virtual', 'virtual_futures', 'virtual_tam', 'virtual_fam')
BOOK_LABELS = (('virtual', 'cip'), ('virtual_futures', 'shorts'), ('virtual_tam', 'tam'), ('virtual_fam', 'fam'))


def book_of(folder):
    try:
        a = json.load(open(os.path.join(folder, 'account.json'), encoding='utf-8'))
    except (OSError, ValueError):
        return None
    if not isinstance(a, dict):
        return None

    def n(v):
        return float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else 0.0
    start, cash, marked, open_, unpriced = n(a.get('start_cash')), n(a.get('cash')), 0.0, 0, 0
    last = a.get('last') if isinstance(a.get('last'), dict) else {}
    for k, v in (a.get('positions') or {}).items():
        if isinstance(v, dict):
            open_ += 1 if n(v.get('contracts')) != 0 else 0
            continue
        q = n(v)
        if abs(q) < 1e-9:     # dust (control_1123's O-USD 4.5e-13)
            continue
        open_ += 1
        price = n((last.get(k) or {}).get('price')) if isinstance(last.get(k), dict) else 0.0
        if price > 0:
            marked += q * price
        else:
            unpriced += 1
    return {'start_cash': round(start, 2), 'cash': round(cash, 2), 'marked': round(marked, 2),
            'equity': round(cash + marked, 2), 'net': round(cash + marked - start, 2), 'open': open_, 'unpriced': unpriced}


def books(main) -> dict:
    reg = R.load_registry(main)
    prod = reg['production']
    cores = []
    for name in [prod] + sorted(n for n in reg['cores'] if n != prod):
        root = R.core_root(main, name, reg)
        bk, net = {}, 0.0
        for k in BOOKS:
            b = book_of(os.path.join(root, 'trading', 'coinbase', k))
            if b is not None:
                net += b['net']
                bk[k] = b
        cost = float(sum(ai_costs(root).values()))     # 0.0, not 0, with no costs (the C++ writes a double)
        cores.append({'core': name, 'production': name == prod, 'books': bk, 'net': round(net, 2),
                      'ai_cost': round(cost, 2), 'net_after_ai': round(net - cost, 2)})
    return {'cores': cores}


def books_summary(b) -> str:
    parts = []
    for c in b['cores']:
        one = ['%s %.2f' % (label, c['books'][k]['net']) for k, label in BOOK_LABELS if k in c['books']]
        if c['ai_cost']:
            one.append('AI cost %.2f' % c['ai_cost'])
        parts.append('%s%s net %.2f (%s)' % (c['core'], ' (PROD)' if c['production'] else '', c['net_after_ai'], ', '.join(one)))
    return 'OCA books (marked to market, since start): ' + '; '.join(parts)


def write_books(main, b) -> str:
    d = os.path.join(main, 'var', 'oca_scoreboard')
    os.makedirs(d, exist_ok=True)
    path = os.path.join(d, 'books.json')
    tmp = path + '.tmp'
    with open(tmp, 'w') as f:
        f.write(json.dumps(b, indent=1) + '\n')
    os.replace(tmp, path)
    return path


def main(argv=None):
    import argparse
    p = argparse.ArgumentParser(prog='python3 -m oca_cores.scoreboard')
    p.add_argument('--data', default=None, help='the main root (default: $OCA_DATA)')
    p.add_argument('--books', action='store_true', help='also every book marked to market (books.json, a second line)')
    args = p.parse_args(argv)
    root = os.path.abspath(args.data) if args.data else R.main_data_dir()
    board = build(root)
    write(root, board)
    apply_kills(root, board)
    print(summary(board))
    if args.books:
        bk = books(root)
        write_books(root, bk)
        print(books_summary(bk))
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
