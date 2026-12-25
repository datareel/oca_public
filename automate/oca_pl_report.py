#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_pl_report.py - the daily P/L report by core and book (owner 12/21/2026: profitability first; oca_prod
# automate/oca_pl_report.py's twin, a42f80b). Read only: every core's books under $OCA_DATA (the production root and
# cores/<name>), realized net of
# fees, for the day and since a start day (default 2026-12-08, the profit fixes):
#   CIP day trader   python3 -m oca_monitor.trades_app --dump rows (Day, Result, Net; oca_prod: cpp/bin/oca_trades --dump)
#   shorts           trading/coinbase/virtual_futures/<day>.jsonl: closed pnl - closed fee - entry_filled fee
#   winter perps     trading/coinbase/virtual_winter/<day>.jsonl: closed net, per setup, plus the open count
#   TAM / FAM        trading/coinbase/virtual_{tam,fam}/hold_book.json: proceeds + held x last price - cost - fees
#                    (price: var/oca_market/products/<newest day>.jsonl), marked, all holds
#
#   automate/oca_pl_report.py [--day YYYY-MM-DD] [--since YYYY-MM-DD] [--out DIR] [--send]
#
# Writes DIR/<day>.md and DIR/latest.md (default $OCA_DATA/var/oca_pl_report); --send mails and pushes the summary
# through automate/oca_alert.sh --no-sms where that sender is installed (oca_prod; the public source has none, so
# --send only says so). Exit 0 written (and sent), 1 a send failed.
import argparse, datetime, glob, json, os, re, subprocess, sys, zoneinfo

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(HERE)
ET = zoneinfo.ZoneInfo('America/New_York')


def cores(main):
    out = [('production', main, [])]
    try:
        reg = json.load(open(os.path.join(main, 'cores', 'registry.json'))).get('cores', {})
    except Exception:
        reg = {}
    for name in sorted(reg):
        if name == 'public':
            continue
        root = os.path.join(main, 'cores', name)
        if os.path.isdir(root):
            out.append((name, root, ['--core', name]))
    return out


def money(s):
    return float(s.replace('$', '').replace(',', '').replace('+', ''))


def cip(args, day, since):
    try:
        env = dict(os.environ, PYTHONPATH=os.path.join(REPO, 'python') + (os.pathsep + os.environ['PYTHONPATH']
                                                                           if os.environ.get('PYTHONPATH') else ''))
        t = subprocess.run([sys.executable, '-m', 'oca_monitor.trades_app', '--mode', 'virtual', '--dump'] + args,
                           capture_output=True, text=True, timeout=120, env=env).stdout
    except Exception:
        return None
    d, s = [0, 0, 0.0], [0, 0, 0.0]
    for line in t.splitlines():
        f = [x.strip() for x in line.split('|')]
        if len(f) > 8 and re.match(r'\d{4}-\d\d-\d\d$', f[0]) and f[4] in ('Win', 'Loss'):
            for acc, ok in ((d, f[0] == day), (s, since <= f[0] <= day)):
                if ok:
                    acc[0] += 1; acc[1] += f[4] == 'Win'; acc[2] += money(f[5])
    return d, s


def jsonl(path):
    try:
        for line in open(path):
            try:
                yield json.loads(line)
            except ValueError:
                pass
    except OSError:
        return


def shorts(root, day, since):
    d, s = [0, 0, 0.0], [0, 0, 0.0]
    for f in sorted(glob.glob(os.path.join(root, 'trading/coinbase/virtual_futures/2026-*.jsonl')) +
                    glob.glob(os.path.join(root, 'trading/coinbase/virtual_futures/20[3-9]*.jsonl'))):
        fd = os.path.basename(f)[:10]
        if not since <= fd <= day:
            continue
        for e in jsonl(f):
            ev, net = e.get('event'), None
            if ev == 'closed':
                net = (e.get('pnl') or 0) - (e.get('fee') or 0)
            elif ev == 'entry_filled' and 'fee' in e:
                net = -(e.get('fee') or 0)
            if net is None:
                continue
            for acc, ok in ((d, fd == day), (s, True)):
                if ok:
                    acc[2] += net
                    if ev == 'closed':
                        acc[0] += 1; acc[1] += net > 0
    return d, s


def winter(root, day, since):
    d, s, setups = [0, 0, 0.0], [0, 0, 0.0], {}
    base = os.path.join(root, 'trading/coinbase/virtual_winter')
    for f in sorted(glob.glob(os.path.join(base, '[0-9]*.jsonl'))):
        fd = os.path.basename(f)[:10]
        if not since <= fd <= day:
            continue
        for e in jsonl(f):
            if e.get('event') != 'closed' or not isinstance(e.get('net'), (int, float)):
                continue
            net = e['net']
            for acc, ok in ((d, fd == day), (s, True)):
                if ok:
                    acc[0] += 1; acc[1] += net > 0; acc[2] += net
            x = setups.setdefault(e.get('setup', '?'), [0, 0, 0.0])
            x[0] += 1; x[1] += net > 0; x[2] += net
    try:
        n_open = len(json.load(open(os.path.join(base, 'account.json'))).get('positions', {}))
    except Exception:
        n_open = None
    return d, s, setups, n_open


def prices(main):
    px = {}
    files = sorted(glob.glob(os.path.join(main, 'var/oca_market/products/*.jsonl')))
    for e in (jsonl(files[-1]) if files else []):
        p = e.get('price')
        if isinstance(p, (int, float)) and p == p and p > 0:
            px[e.get('product_id')] = p
    return px


def holds(root, book, px):
    try:
        h = json.load(open(os.path.join(root, 'trading/coinbase', book, 'hold_book.json')))
    except Exception:
        return None
    n, pl, n_open = 0, 0.0, 0
    for p in h.values():
        price = px.get(p.get('product'))
        held = p.get('held') or 0
        pl += (p.get('proceeds') or 0) + (held * price if price else 0) - (p.get('cost') or 0) - (p.get('fees') or 0)
        n += 1; n_open += 0 if p.get('closed') else 1
    return n, n_open, pl


def fmt(acc):
    return '%d trades, %d won, %s' % (acc[0], acc[1], ('+$%.2f' if acc[2] >= 0 else '-$%.2f') % abs(acc[2]))


def usd(x):
    return ('+$%.0f' if x >= 0 else '-$%.0f') % abs(x)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--day', default=datetime.datetime.now(ET).strftime('%Y-%m-%d'))
    ap.add_argument('--since', default='2026-12-08')
    ap.add_argument('--out', default='')
    ap.add_argument('--send', action='store_true')
    a = ap.parse_args()
    main_root = os.environ.get('OCA_DATA') or os.environ.get('OCAdata') or os.path.expanduser('~/oca_data')
    out = a.out or os.path.join(main_root, 'var', 'oca_pl_report')
    px = prices(main_root)
    lines = ['# OCA daily P/L %s' % a.day, '',
             'Realized, net of fees: the day, and since %s (TAM / FAM: all holds marked at the last price).' % a.since, '']
    tot_day = tot_since = 0.0
    summary = []
    for name, root, args in cores(main_root):
        rows = []
        c = cip(args, a.day, a.since)
        if c and (c[1][0] or c[0][0]):
            rows.append(('Day trader', c[0], c[1]))
        sh = shorts(root, a.day, a.since)
        if sh[1][0] or sh[1][2]:
            rows.append(('Shorts', sh[0], sh[1]))
        w = winter(root, a.day, a.since)
        if w[1][0] or w[3]:
            rows.append(('Winter perps (%s open)' % (w[3] if w[3] is not None else '?'), w[0], w[1]))
        hl = []
        for book, label in (('virtual_tam', 'TAM'), ('virtual_fam', 'FAM')):
            r = holds(root, book, px)
            if r and r[0]:
                hl.append('%s %d holds (%d open) marked %s' % (label, r[0], r[1], usd(r[2])))
        if not rows and not hl:
            continue
        cd = sum(r[1][2] for r in rows); cs = sum(r[2][2] for r in rows)
        tot_day += cd; tot_since += cs
        lines.append('## %s: day %s, since %s %s' % (name, usd(cd), a.since[5:], usd(cs)))
        for label, d, s in rows:
            lines.append('- %s: day %s; since %s' % (label, fmt(d), fmt(s)))
        if w[2]:
            lines.append('- Winter by setup since %s: %s' % (a.since[5:], '; '.join('%s %d trades %d won %s' % (k, v[0], v[1], usd(v[2])) for k, v in sorted(w[2].items()))))
        for x in hl:
            lines.append('- ' + x)
        lines.append('')
        summary.append('%s %s' % (name, usd(cd)))
    lines.insert(4, '**All cores: day %s, since %s %s** (TAM / FAM not included)' % (usd(tot_day), a.since[5:], usd(tot_since)))
    lines.insert(5, '')
    text = '\n'.join(lines) + '\n'
    os.makedirs(out, exist_ok=True)
    for fn in (a.day + '.md', 'latest.md'):
        tmp = os.path.join(out, fn + '.tmp')
        open(tmp, 'w').write(text)
        os.replace(tmp, os.path.join(out, fn))
    print('OCA P/L %s: day %s, since %s %s (%s)' % (a.day, usd(tot_day), a.since, usd(tot_since), os.path.join(out, a.day + '.md')))
    if a.send:
        first = 'Day %s, since %s %s. %s' % (usd(tot_day), a.since[5:], usd(tot_since), ', '.join(summary))
        if not os.path.exists(os.path.join(HERE, 'oca_alert.sh')):
            print('--send: no alert sender here (automate/oca_alert.sh is oca_prod\'s); the report is written only')
            return 0
        r = subprocess.run([os.path.join(HERE, 'oca_alert.sh'), '--no-sms', 'OCA daily P/L %s' % a.day],
                           input=first + '\n\n' + text, text=True)
        return 0 if r.returncode == 0 else 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
