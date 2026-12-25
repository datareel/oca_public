# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA manual trade window (Tk; oca_prod cpp/oca_manual_trade carried over): a person enters buys and sells and
changes or cancels them; the trader places and works them (oca_trader/manual.py) on its next cycle.

    python3 -m oca_monitor.manual_trade_app [--data DIR] [--core NAME] [--mode MODE] [--coin PRODUCT] [--side buy|sell]

DEV (oca_public) trades virtual only: the account list has only the virtual modes (no live, no live preview).
Left, the ticket: the coin and its last price, Buy / Sell, Limit or Market, up to 9 tranches (price and size in
coins, or dollars converted at the price), a stop, up to 9 sell targets (buys), today only or until cancelled, a
note. The summary under it is the ticket checked as the trader will check it (manual.plan_of / problems): every
order, the cost and average, the gain at each target, the loss at the stop, the problems and the warnings.
Place... asks to confirm and writes the ticket file. Right: the tickets (manual/status.json) with Change and Cancel,
the manual holdings, the coin's 5 minute prices today with the ticket's levels.
    --check FILE.json   print the summary of a ticket form ({coin, side, type, dollars, tranches, stop, targets,
                        duration, note}) with no window (the tests)
"""

from __future__ import annotations

import datetime
import json
import os
import random
import sys
import time

from oca_trader import manual
from oca_trader.planner import round_down

from . import cockpit_model as ck
from .cockpit_app import parse_args
from .common import NAN, data_roots, dump_indent, et_day, et_of, isnan, main_root, money, num, pal, parse_line, price, \
    qty, read_csv, read_json, read_text, keep_roots_fresh

ROWS = 9


def mode_dir(root, mode):
    return root + '/trading/coinbase/' + mode


def dev_modes(root):
    try:
        ms = [n for n in os.listdir(root + '/trading/coinbase') if os.path.isdir(root + '/trading/coinbase/' + n)]
    except OSError:
        ms = []
    ms = [m for m in ms if m.startswith('virtual') and m != 'virtual_futures']
    if 'virtual' not in ms:
        ms.append('virtual')
    return sorted(ms)


def coins(main, prices):
    s = set(prices)
    for f in ('/screeners/cip/reports/cip_daytrade_top10.csv', '/screeners/cip/reports/cip_candidates.csv'):
        for r in read_csv(main + f):
            if r.get('Product'):
                s.add(r['Product'])
    return sorted(s)


def today_prices(main, coin):
    out = []
    day = et_day(int(time.time()))
    for line in read_text(main + '/var/oca_market/candles/FIVE_MINUTE/' + day + '/' + coin + '.jsonl').split('\n'):
        try:
            c = parse_line(line)
        except ValueError:
            continue
        st = c.get('start', '') if isinstance(c, dict) else ''
        close = c.get('close') if isinstance(c, dict) else None
        if not isinstance(st, str) or len(st) < 19 or not isinstance(close, (int, float)) or isinstance(close, bool):
            continue
        try:
            t = int(datetime.datetime(int(st[0:4]), int(st[5:7]), int(st[8:10]), int(st[11:13]), int(st[14:16]),
                                      tzinfo=datetime.timezone.utc).timestamp()) + 300
        except ValueError:
            continue
        et = et_of(t)
        if et.strftime('%Y-%m-%d') != day:
            continue
        out.append((et.hour * 3600 + et.minute * 60, float(close)))
    return out


def new_id():
    et = et_of(int(time.time()))
    return 'm%02d%02d%02d%02d%02d%02d%04x' % (et.year % 100, et.month, et.day, et.hour, et.minute, et.second,
                                             random.getrandbits(16))


def _num(s) -> float:
    t = str(s or '').strip()
    if not t:
        return NAN
    try:
        return float(t)
    except ValueError:
        return NAN


def ticket_doc(form, tid, last):
    """The form as a ticket document (sizes in coins); also the Value column of each row."""
    et = et_of(int(time.time()))
    market = form['type'] == 'Market'
    buy = form['side'] == 'Buy'
    values = {'tranches': [], 'targets': []}

    def ladder(rows, tranche, key):
        out = []
        for p_text, s_text in rows:
            p, sz = _num(p_text), _num(s_text)
            if isnan(p) and isnan(sz):
                values[key].append('')
                continue
            ref = last if tranche and market else p
            c = (sz / ref if ref > 0 else NAN) if form['dollars'] else sz
            out.append({'price': None if (tranche and market) or isnan(p) else p,
                        'size': None if isnan(c) else round_down(c, 1e-8)})
            values[key].append('' if isnan(c) or not ref > 0 else money(c * ref))
        return out
    stop = _num(form['stop'])
    d = {'id': tid, 'created': et.strftime('%Y-%m-%dT%H:%M:%S'), 'actor': os.environ.get('USER') or 'unknown',
         'product': form['coin'].strip().upper(), 'side': 'BUY' if buy else 'SELL',
         'order_type': 'MARKET' if market else 'LIMIT', 'tranches': ladder(form['tranches'], True, 'tranches'),
         'stop': None if isnan(stop) else stop, 'targets': ladder(form['targets'], False, 'targets') if buy else [],
         'duration': 'day' if form['duration'] == 'today only (ET)' else 'gtc', 'note': form['note']}
    return d, values


def summary(form, d, last, status, root, mode, changing=''):
    """The ticket checked as the trader checks it: (text, problems, warnings, levels)."""
    plan = manual.plan_of(d)
    problems = manual.problems(d, plan)
    warnings = []
    buy = d['side'] == 'BUY'
    coin = d['product']
    if read_text(root + '/trading/KILL') and buy:
        warnings.append('the kill switch is tripped: buys wait until it is cleared')
    s, cost, q = '', 0.0, 0.0
    for t in plan['tranches']:
        sz = t['size'] or 0.0
        px = last if t['price'] is None else t['price']
        s += ('BUY ' if buy else 'SELL ') + qty(sz) + ' ' + coin + (' at market (about ' + price(px) + ')' if t['price'] is None
                                                                  else ' limit ' + price(px)) + \
            ' = ' + ('-' if isnan(px) else money(sz * px)) + '\n'
        if not isnan(px):
            cost += sz * px
            q += sz
        if not isnan(last) and not isnan(px) and last > 0 and abs(px / last - 1) > 0.25:
            warnings.append('a price %.0f%% from the last price' % (100 * (px / last - 1)))
    if q > 0:
        s += ('Cost ' if buy else 'Proceeds ') + money(cost) + ', average ' + price(cost / q) + '\n'
    stop = plan['stop']
    if buy and stop is not None and q > 0:
        s += 'Stop ' + price(stop) + ': a loss of about ' + money(q * (cost / q - stop)) + ' if everything filled\n'
    left = q
    for t in plan['targets']:
        sz, px = t['size'] or 0.0, t['price'] or 0.0
        sold = min(sz, left)
        left -= sold
        if q > 0:
            s += 'Sell ' + qty(sold) + ' at ' + price(px) + ': ' + money(sold * (px - cost / q), True) + '\n'
    acct = read_json(mode_dir(root, mode) + '/account.json')
    if buy and isinstance(acct, dict) and cost > num(acct, 'cash'):
        warnings.append("the cost is over the account's cash " + money(num(acct, 'cash')))
    if not buy:
        held = 0.0
        h = status.get('holdings') if isinstance(status, dict) else None
        if isinstance(h, dict) and coin in h:
            held = num(h[coin], 'qty')
        if q > held + 1e-9:
            warnings.append('manual tickets hold %s %s: the trader sells only coins manual tickets bought' % (qty(held), coin))
    if problems:
        s += '\nCannot be placed:\n' + ''.join('  - ' + p + '\n' for p in problems)
    if warnings:
        s += '\nWarnings:\n' + ''.join('  - ' + w + '\n' for w in warnings)
    if changing:
        s = 'CHANGING ticket ' + changing + ' (what has not filled is placed again)\n\n' + s
    levels = [('buy' if buy else 'sell', t['price'], pal.accent if buy else pal.up) for t in plan['tranches'] if t['price'] is not None]
    if stop is not None:
        levels.append(('stop', stop, pal.down))
    levels += [('target', t['price'], pal.up) for t in plan['targets'] if t['price'] is not None]
    return s, problems, warnings, levels


def ticket_rows(status):
    rows = []
    tickets = status.get('tickets') if isinstance(status, dict) else None
    for t in reversed(tickets if isinstance(tickets, list) else []):
        plan = t.get('plan') if isinstance(t.get('plan'), dict) else {}
        ps = ''
        for x in plan.get('tranches') or []:
            pr = x.get('price')
            ps += (', ' if ps else '') + qty(num(x, 'size')) + (' @ ' + price(num(x, 'price')) if isinstance(pr, (int, float)) and
                                                                not isinstance(pr, bool) else ' market')
        if isinstance(plan.get('stop'), (int, float)) and not isinstance(plan.get('stop'), bool):
            ps += '; stop ' + price(num(plan, 'stop'))
        for x in plan.get('targets') or []:
            ps += '; sell ' + qty(num(x, 'size')) + ' @ ' + price(num(x, 'price'))
        os_ = ''
        for o in t.get('orders') or []:
            if str(o.get('status', '')) in ('OPEN', 'PLACED', 'PENDING'):
                os_ += (', ' if os_ else '') + '%s %s %s @ %s' % (o.get('leg', ''), o.get('side', ''), qty(num(o, 'base_size')),
                                                               price(num(o, 'limit_price', num(o, 'stop_price', NAN))))
        st = str(t.get('status', ''))
        v = num(t, 'version')
        rows.append(([str(t.get('id', '')), str(t.get('product', '')), str(t.get('side', '')),
                      st + (' v%d' % int(v) if v > 1 else ''), ps, qty(num(t, 'bought')), qty(num(t, 'sold')), os_,
                      str(t.get('note', '')) + ('  [' + str(t['reason']) + ']' if t.get('reason') else '')],
                     pal.accent if st == 'active' else pal.down if st == 'refused' else pal.up if st == 'done' else pal.muted, t))
    return rows


class ManualWindow:
    def __init__(self, main, core, mode, coin, side):
        import tkinter as tk
        from tkinter import ttk
        from .common import Table, new_root
        self.main = main
        self.roots = data_roots(main)
        self.root = new_root('oca_manual_trade_tk', 'OCA manual trade')
        self.root.geometry('1500x960')
        bar = ttk.Frame(self.root)
        bar.pack(fill='x', padx=8, pady=8)
        ttk.Label(bar, text='OCA manual trade', font=('TkDefaultFont', 13, 'bold')).pack(side='left', padx=(0, 12))
        labels = [r.label for r in self.roots]
        self.root_v = tk.StringVar(value=next((r.label for r in self.roots if r.name == core), labels[0]))
        rc = ttk.Combobox(bar, textvariable=self.root_v, values=labels, state='readonly', width=44)
        keep_roots_fresh(self.root, rc, self.roots, main, self.root_v)   # 12/23: new cores with no restart
        rc.pack(side='left', padx=4)
        ttk.Label(bar, text='Account').pack(side='left', padx=(8, 2))
        self.mode_v = tk.StringVar()
        self.mode_c = ttk.Combobox(bar, textvariable=self.mode_v, state='readonly', width=14)
        self.mode_c.pack(side='left')
        self.acct = tk.Label(bar, text='', bg=pal.bg, font=('TkDefaultFont', 10, 'bold'))
        self.acct.pack(side='left', padx=10)
        pw = ttk.PanedWindow(self.root, orient='horizontal')
        pw.pack(fill='both', expand=True, padx=4, pady=4)
        left = ttk.Frame(pw)
        pw.add(left, weight=1)
        self.mode_note = ttk.Label(left, text='Virtual: the simulated account (Coinbase prices and the fill model)')
        self.mode_note.pack(anchor='w', padx=6, pady=6)
        f = ttk.Frame(left)
        f.pack(fill='x', padx=6)
        ttk.Label(f, text='Coin').grid(row=0, column=0, sticky='w')
        self.coin_v = tk.StringVar(value=coin)
        self.coin_c = ttk.Combobox(f, textvariable=self.coin_v, width=22)
        self.coin_c.grid(row=0, column=1, sticky='w')
        self.last_l = ttk.Label(f, text='')
        self.last_l.grid(row=0, column=2, sticky='w', padx=8)
        ttk.Label(f, text='Side').grid(row=1, column=0, sticky='w')
        self.side_v = tk.StringVar(value='Sell' if side == 'sell' else 'Buy')
        sf = ttk.Frame(f)
        sf.grid(row=1, column=1, sticky='w')
        for s in ('Buy', 'Sell'):
            ttk.Radiobutton(sf, text=s, value=s, variable=self.side_v, command=self.recheck).pack(side='left')
        ttk.Label(f, text='Order').grid(row=2, column=0, sticky='w')
        of = ttk.Frame(f)
        of.grid(row=2, column=1, columnspan=2, sticky='w')
        self.type_v = tk.StringVar(value='Limit')
        ttk.Combobox(of, textvariable=self.type_v, values=('Limit', 'Market'), state='readonly', width=8).pack(side='left')
        self.units_v = tk.StringVar(value='size in dollars')
        ttk.Combobox(of, textvariable=self.units_v, values=('size in coins', 'size in dollars'), state='readonly',
                     width=16).pack(side='left', padx=6)
        ttk.Label(left, text='Tranches (a ladder: each a limit order)', font=('TkDefaultFont', 10, 'bold')).pack(anchor='w', padx=6, pady=(8, 0))
        self.tr = self.grid(left)
        sf2 = ttk.Frame(left)
        sf2.pack(fill='x', padx=6)
        ttk.Label(sf2, text='Stop').pack(side='left')
        self.stop_v = tk.StringVar()
        ttk.Entry(sf2, textvariable=self.stop_v, width=16).pack(side='left', padx=6)
        self.tg_label = ttk.Label(left, text='Sell targets for what fills (with the stop: brackets)', font=('TkDefaultFont', 10, 'bold'))
        self.tg_label.pack(anchor='w', padx=6, pady=(8, 0))
        self.tg = self.grid(left)
        f3 = ttk.Frame(left)
        f3.pack(fill='x', padx=6)
        ttk.Label(f3, text='Lasts').grid(row=0, column=0, sticky='w')
        self.dur_v = tk.StringVar(value='until cancelled')
        ttk.Combobox(f3, textvariable=self.dur_v, values=('until cancelled', 'today only (ET)'), state='readonly',
                     width=16).grid(row=0, column=1, sticky='w')
        ttk.Label(f3, text='Note').grid(row=1, column=0, sticky='w')
        self.note_v = tk.StringVar()
        ttk.Entry(f3, textvariable=self.note_v, width=44).grid(row=1, column=1, sticky='we')
        bf = ttk.Frame(left)
        bf.pack(fill='x', padx=6, pady=6)
        self.place_b = ttk.Button(bf, text='Place...', command=self.on_place)
        self.place_b.pack(side='left')
        ttk.Button(bf, text='Clear', command=self.clear).pack(side='left', padx=8)
        self.summary_t = tk.Text(left, height=14, wrap='word')
        self.summary_t.pack(fill='both', expand=True, padx=6, pady=6)
        right = ttk.Frame(pw)
        pw.add(right, weight=2)
        self.chart = tk.Canvas(right, background=pal.surface, highlightthickness=0, height=230)
        self.chart.pack(fill='x', padx=4, pady=4)
        nb = ttk.Notebook(right)
        nb.pack(fill='both', expand=True, padx=4, pady=4)
        tp = ttk.Frame(nb)
        self.tickets = Table(tp, [('Ticket', 150), ('Coin', 100), ('Side', 50), ('Status', 80), ('Plan', 280),
                                  ('Bought', 90), ('Sold', 90), ('Working orders', 260), ('Note', 200)])
        self.tickets.frame.pack(fill='both', expand=True)
        tb = ttk.Frame(tp)
        tb.pack(fill='x', pady=4)
        ttk.Button(tb, text='Change...', command=self.on_change).pack(side='left')
        ttk.Button(tb, text='Cancel ticket...', command=self.on_cancel).pack(side='left', padx=6)
        self.detail = tk.Text(tp, height=8, font=('TkFixedFont', 9))
        self.detail.pack(fill='x')
        nb.add(tp, text='Manual tickets')
        self.holdings = Table(nb, [('Coin', 120), ('Held', 120), ('Avg cost', 120), ('Last', 120), ('Value', 120), ('P&L', 120)])
        nb.add(self.holdings.frame, text='Manual holdings')
        self.tickets.tree.bind('<<TreeviewSelect>>', lambda e: self.show_ticket())
        self.holdings.tree.bind('<Double-1>', self.sell_holding)
        for v in (self.coin_v, self.type_v, self.units_v, self.stop_v, self.note_v, self.dur_v):
            v.trace_add('write', lambda *a: self.recheck())
        rc.bind('<<ComboboxSelected>>', lambda e: (self.fill_modes(self.mode_v.get()), self.reload()))
        self.mode_c.bind('<<ComboboxSelected>>', lambda e: self.reload())
        self.changing, self.status, self.prices, self.ticket_list = '', None, {}, []
        self.problems = []
        self.fill_modes(mode)
        self.reload()
        self.tick()

    def grid(self, parent):
        import tkinter as tk
        from tkinter import ttk
        g = ttk.Frame(parent)
        g.pack(anchor='w', padx=6, pady=4)
        for c, h in enumerate(('Price', 'Size', 'Value')):
            ttk.Label(g, text=h).grid(row=0, column=c + 1, sticky='w')
        rows = []
        for r in range(ROWS):
            ttk.Label(g, text=str(r + 1)).grid(row=r + 1, column=0)
            pv, sv = tk.StringVar(), tk.StringVar()
            pe = ttk.Entry(g, textvariable=pv, width=14)
            pe.grid(row=r + 1, column=1)
            ttk.Entry(g, textvariable=sv, width=14).grid(row=r + 1, column=2)
            val = ttk.Label(g, text='', width=14)
            val.grid(row=r + 1, column=3, sticky='w')
            pv.trace_add('write', lambda *a: self.recheck())
            sv.trace_add('write', lambda *a: self.recheck())
            rows.append((pv, sv, val, pe))
        return rows

    def rootsel(self):
        return next((r for r in self.roots if r.label == self.root_v.get()), self.roots[0])

    def fill_modes(self, want):
        ms = dev_modes(self.rootsel().root)
        self.mode_c.configure(values=ms)
        w = want or 'virtual'
        self.mode_v.set(w if w in ms else ms[0])

    def form(self):
        return {'coin': self.coin_v.get(), 'side': self.side_v.get(), 'type': self.type_v.get(),
                'dollars': self.units_v.get() == 'size in dollars',
                'tranches': [(p.get(), s.get()) for p, s, _v, _e in self.tr],
                'targets': [(p.get(), s.get()) for p, s, _v, _e in self.tg],
                'stop': self.stop_v.get(), 'duration': self.dur_v.get(), 'note': self.note_v.get()}

    def last(self):
        return self.prices.get(self.coin_v.get().strip().upper(), NAN)

    def tick(self):
        self.reload(False)
        self.root.after(5000, self.tick)

    def reload(self, full=True):
        s = ck.Snapshot()
        s.now = int(time.time())
        ck.load_prices(self.main, s.now, s)
        self.prices = s.prices
        if full:
            self.coin_c.configure(values=coins(self.main, self.prices))
        mode, r = self.mode_v.get(), self.rootsel()
        d = mode_dir(r.root, mode)
        self.status = read_json(d + '/manual/status.json')
        acct = read_json(d + '/account.json')
        kill = read_text(r.root + '/trading/KILL')
        a = mode + ' account' + (': cash ' + money(num(acct, 'cash')) if isinstance(acct, dict) else '')
        if kill:
            a += '   KILL SWITCH: no new buys'
        self.acct.configure(text=a, fg=pal.live if kill else pal.text)
        keep = self.tickets.selected()
        keep_id = self.ticket_list[keep][2].get('id') if 0 <= keep < len(self.ticket_list) else ''
        self.ticket_list = ticket_rows(self.status)
        self.tickets.fill([r[0] for r in self.ticket_list], [r[1] for r in self.ticket_list])
        for i, row in enumerate(self.ticket_list):
            if keep_id and row[2].get('id') == keep_id:
                self.tickets.tree.selection_set(str(i))
        rows = []
        h = self.status.get('holdings') if isinstance(self.status, dict) else None
        for k in sorted(h if isinstance(h, dict) else {}):
            q, avg = num(h[k], 'qty'), num(h[k], 'avg_cost')
            last = self.prices.get(k, num(h[k], 'last', NAN))
            rows.append([k, '%.10g' % q, price(avg), price(last), '-' if isnan(last) else money(q * last),
                         '-' if isnan(last) else money(q * (last - avg), True)])
        self.holdings.fill(rows)
        self.recheck()

    def recheck(self):
        if not hasattr(self, 'summary_t'):
            return
        buy = self.side_v.get() == 'Buy'
        for p, s, v, e in self.tg:
            e.configure(state='normal' if buy else 'disabled')
        market = self.type_v.get() == 'Market'
        for p, s, v, e in self.tr:
            e.configure(state='disabled' if market else 'normal')
        last = self.last()
        self.last_l.configure(text='no price yet' if isnan(last) else 'last ' + price(last))
        d, values = ticket_doc(self.form(), self.changing or 'm0000000000000000', last)
        for (p, s, v, e), txt in zip([x for x in self.tr if x[0].get().strip() or x[1].get().strip()], values['tranches']):
            v.configure(text=txt)
        for (p, s, v, e), txt in zip([x for x in self.tg if x[0].get().strip() or x[1].get().strip()], values['targets']):
            v.configure(text=txt)
        r = self.rootsel()
        text, self.problems, _w, levels = summary(self.form(), d, last, self.status, r.root, self.mode_v.get(), self.changing)
        self.summary_t.delete('1.0', 'end')
        self.summary_t.insert('end', text)
        self.place_b.configure(text='Change ticket...' if self.changing else 'Place...',
                               state='normal' if not self.problems else 'disabled')
        coin = d['product']
        self.paint(coin, today_prices(self.main, coin) if coin else [], levels)

    def paint(self, coin, px, lv):
        c = self.chart
        c.delete('all')
        W, H = max(300, c.winfo_width()), max(200, c.winfo_height())
        c.create_text(10, 6, anchor='nw', text=coin + ": 5 minute prices today (ET) and the ticket's levels" if coin else 'Pick a coin',
                      fill=pal.text, font=('TkDefaultFont', 10, 'bold'))
        if len(px) < 2:
            c.create_text(10, 30, anchor='nw', text='No prices for this coin in the market cache today.', fill=pal.muted)
            return
        lo, hi = min(p for _t, p in px), max(p for _t, p in px)
        for _n, v, _c in lv:
            if lo * 0.5 < v < hi * 2:
                lo, hi = min(lo, v), max(hi, v)
        if hi <= lo:
            hi = lo * 1.01 + 1e-12
        left, right, top, bot = 10, W - 110, 30, H - 22

        def X(s):
            return left + int(s / 86400 * (right - left))

        def Y(v):
            return bot - int((v - lo) / (hi - lo) * (bot - top))
        for h in range(0, 25, 4):
            c.create_line(X(h * 3600), top, X(h * 3600), bot, fill=pal.border)
            c.create_text(X(h * 3600) - 12, bot + 4, anchor='nw', text='%02d:00' % (h % 24), fill=pal.muted, font=('TkDefaultFont', 8))
        for n, v, col in lv:
            if lo <= v <= hi:
                c.create_line(left, Y(v), right, Y(v), fill=col, dash=(4, 3))
                c.create_text(right + 4, Y(v) - 6, anchor='nw', text=n + ' ' + price(v), fill=col, font=('TkDefaultFont', 8))
        pts = []
        for s, p in px:
            pts += [X(s), Y(p)]
        c.create_line(*pts, fill=pal.text)
        c.create_text(right + 4, Y(px[-1][1]) - 6, anchor='nw', text=price(px[-1][1]), fill=pal.text, font=('TkDefaultFont', 8))

    def clear(self):
        self.changing = ''
        for g in (self.tr, self.tg):
            for p, s, v, e in g:
                p.set('')
                s.set('')
                v.configure(text='')
        self.stop_v.set('')
        self.note_v.set('')
        self.type_v.set('Limit')
        self.dur_v.set('until cancelled')
        self.recheck()

    def on_place(self):
        from tkinter import messagebox
        from .common import tell
        self.recheck()
        if self.problems:
            return
        mode = self.mode_v.get()
        if not mode.startswith('virtual'):
            tell(self.root, 'Not allowed here', 'oca_public trades virtual accounts only.', 'warning')
            return
        tid = self.changing or new_id()
        d, _v = ticket_doc(self.form(), tid, self.last())
        what = self.summary_t.get('1.0', 'end')
        if not messagebox.askyesno('Change the ticket' if self.changing else 'Place the ticket',
                                   'The trader places these orders on its next cycle (within a minute):\n\n' + what,
                                   parent=self.root, default='no'):
            return
        dr = mode_dir(self.rootsel().root, mode) + '/manual/tickets/'
        from .actions import write_atomic
        if not self.changing:
            ok = write_atomic(dr + tid + '.json', dump_indent(d) + '\n')
        else:
            n = 1
            while os.path.exists(dr + tid + '.change.%d.json' % n):
                n += 1
            ok = write_atomic(dr + tid + '.change.%d.json' % n,
                              dump_indent({k: d[k] for k in ('order_type', 'tranches', 'stop', 'targets')}) + '\n')
        if not ok:
            tell(self.root, 'Not written', 'Could not write in ' + dr, 'error')
            return
        tell(self.root, 'Change sent' if self.changing else 'Ticket placed',
             'Ticket ' + tid + ' is with the trader; its orders show here within a minute.')
        self.clear()
        self.reload()

    def selected(self):
        i = self.tickets.selected()
        return self.ticket_list[i][2] if 0 <= i < len(self.ticket_list) else None

    def show_ticket(self):
        t = self.selected()
        self.detail.delete('1.0', 'end')
        if t is not None:
            self.detail.insert('end', json.dumps(t, indent=1, sort_keys=True))
            if not self.changing:
                self.coin_v.set(str(t.get('product', '')))

    def on_change(self):
        from .common import tell
        t = self.selected()
        if t is None:
            tell(self.root, 'Change', 'Pick an active ticket first.')
            return
        if t.get('status') != 'active':
            tell(self.root, 'Change', 'Only an active ticket can change (this one is %s).' % t.get('status'))
            return
        self.clear()
        self.changing = str(t.get('id', ''))
        self.coin_v.set(str(t.get('product', '')))
        self.side_v.set('Sell' if t.get('side') == 'SELL' else 'Buy')
        plan = t.get('plan') if isinstance(t.get('plan'), dict) else {}
        self.type_v.set('Market' if plan.get('order_type') == 'MARKET' else 'Limit')
        self.units_v.set('size in coins')
        for row, x in zip(self.tr, plan.get('tranches') or []):
            if isinstance(x.get('price'), (int, float)):
                row[0].set('%.10g' % num(x, 'price'))
            row[1].set('%.10g' % num(x, 'size'))
        for row, x in zip(self.tg, plan.get('targets') or []):
            row[0].set('%.10g' % num(x, 'price'))
            row[1].set('%.10g' % num(x, 'size'))
        if isinstance(plan.get('stop'), (int, float)):
            self.stop_v.set('%.10g' % num(plan, 'stop'))
        self.recheck()

    def on_cancel(self):
        from tkinter import messagebox
        from .actions import write_atomic
        from .common import tell
        t = self.selected()
        if t is None or t.get('status') != 'active':
            tell(self.root, 'Cancel', 'Pick an active ticket first.')
            return
        tid = str(t.get('id', ''))
        if not messagebox.askyesno('Cancel the ticket', 'Cancel ticket %s (%s %s)? Its working orders are cancelled on the '
                                   "trader's next cycle; coins it bought stay held (sell them with a sell ticket)." %
                                   (tid, t.get('side', ''), t.get('product', '')), parent=self.root, default='no'):
            return
        if not write_atomic(mode_dir(self.rootsel().root, self.mode_v.get()) + '/manual/tickets/' + tid + '.cancel', ''):
            tell(self.root, 'Not written', 'Could not write the cancel request.', 'error')
        self.reload()

    def sell_holding(self, e):
        i = self.holdings.row_at(e)
        if i < 0:
            return
        row = self.holdings.rows[i]
        self.clear()
        self.coin_v.set(row[0])
        self.side_v.set('Sell')
        self.units_v.set('size in coins')
        self.tr[0][1].set(row[1])
        self.recheck()


def check_text(data, core, mode, form_path):
    """--check: the summary of a form with no window."""
    root = data
    for d in data_roots(data):
        if d.name == core:
            root = d.root
    form = json.load(open(form_path))
    form.setdefault('targets', [])
    form.setdefault('stop', '')
    form.setdefault('duration', 'until cancelled')
    form.setdefault('note', '')
    s = ck.Snapshot()
    s.now = int(time.time())
    ck.load_prices(data, s.now, s)
    last = s.prices.get(form['coin'].strip().upper(), NAN) if 'last' not in form else float(form['last'])
    doc, values = ticket_doc(form, 'm0000000000000000', last)
    status = read_json(mode_dir(root, mode) + '/manual/status.json')
    text, problems, _w, _l = summary(form, doc, last, status, root, mode)
    return text + ('problems: %d\n' % len(problems))


def main(argv=None):
    o = parse_args(sys.argv[1:] if argv is None else argv,
                   'usage: manual_trade_app [--data DIR] [--core NAME] [--mode MODE] [--coin PRODUCT] [--side buy|sell] '
                   '[--check FORM.json]', ('data', 'core', 'mode', 'coin', 'side', 'check'))
    data = o['data'] or main_root()
    if o['check']:
        sys.stdout.write(check_text(data, o['core'], o['mode'] or 'virtual', o['check']))
        return 0
    ManualWindow(data, o['core'], o['mode'], o['coin'], o['side']).root.mainloop()
    return 0


if __name__ == '__main__':
    sys.exit(main())
