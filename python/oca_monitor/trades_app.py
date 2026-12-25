# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA trades window (Tk): one trader's positions and results (oca_prod cpp/oca_trades carried over). Read only,
except the right-click trader actions (actions.py, virtual traders only).

    python3 -m oca_monitor.trades_app [--data DIR] [--core NAME] [--mode MODE] [--dump]

Cards: today, open positions, working orders, this week, all days. Chart: net by day (bars) with the running total
(line). Tables: open positions, working orders, every round trip, the days, and what works (by entry style, exit
mode and how the trade ended). Refreshes every 10 seconds. --dump prints the same as oca_trades --dump.
"""

from __future__ import annotations

import datetime
import os
import sys

from . import actions
from . import cockpit_model as ck
from .cockpit_app import parse_args
from .common import keep_roots_fresh, card, data_roots, et_of, fmt, fnum, isnan, main_root, money, pal, price, qty


class Group:
    def __init__(self):
        self.n = self.wins = 0
        self.net = self.fees = 0.0


class Results:
    def __init__(self):
        self.acct = None
        self.trades, self.days = [], []
        self.by = {}
        self.week = self.fees = 0.0
        self.wins = self.closed = 0


def load(main, root, root_name, production, mode):
    r = Results()
    s = ck.load([ck.Root(root_name, main, True)])
    s.accounts = []
    a = ck.Account(root_name, root, mode, production)
    ck.load_account(a, s)
    r.acct, r.trades, r.days = a, a.trades, a.days
    et = et_of(s.now)
    week_start = et.date() - datetime.timedelta(days=et.weekday())
    for t in r.trades:
        res = t.get('Result', '')
        net, fee = fnum(t.get('Net', '')), fnum(t.get('Fees', ''))
        r.fees += fee
        d = t.get('Day', '')
        if len(d) == 10:
            try:
                if datetime.date(int(d[0:4]), int(d[5:7]), int(d[8:10])) >= week_start:
                    r.week += net
            except ValueError:
                pass
        if res not in ('Win', 'Loss'):
            continue
        r.closed += 1
        if res == 'Win':
            r.wins += 1
        for by, key in (('Entry style', t.get('Entry', '')), ('Exit mode', t.get('Exit_Mode', '')),
                        ('How it ended', t.get('Exits', '') or '-')):
            g = r.by.setdefault(by, {}).setdefault(key or '-', Group())
            g.n += 1
            g.wins += res == 'Win'
            g.net += net
            g.fees += fee
    return r


def trade_rows(r):
    rows, colours = [], []
    for t in reversed(r.trades):
        g = t.get
        net = fnum(g('Net', ''))
        rows.append([g('Day', ''), g('Product', ''), g('Entry', ''), g('Exit_Mode', ''), g('Result', ''), money(net, True),
                     fmt('%.2f%%', 100 * fnum(g('Net_Pct', ''))), money(fnum(g('Fees', ''))), money(fnum(g('Cost', ''))),
                     price(fnum(g('Avg_Buy', ''))) if g('Avg_Buy', '') else '',
                     price(fnum(g('Avg_Sell', ''))) if g('Avg_Sell', '') else '', g('Exits', '')])
        colours.append(pal.up if net >= 0 else pal.down)
    return rows, colours


def work_rows(r):
    rows = []
    for by in sorted(r.by):
        for key in sorted(r.by[by]):
            g = r.by[by][key]
            rows.append([by, key, str(g.n), str(g.wins), fmt('%.0f%%', 100.0 * g.wins / g.n if g.n else 0.0),
                         money(g.net, True), money(g.net / g.n if g.n else 0, True), money(g.fees)])
    return rows


def g6(v):
    return '%g' % v


def pick_root(data, core):
    root, name, prod = data, 'public', True
    for d in data_roots(data):
        if d.name == core or (not core and d.production):
            root, name, prod = d.root, d.name, d.production
    return root, name, prod


def dump_text(data, core, mode):
    root, name, prod = pick_root(data, core)
    r = load(data, root, name, prod, mode)
    out = ['OCA trades %s %s: today %s, week %s, to date %s, %d closed, %d won, fees %s' % (
        root, mode, g6(r.acct.today_net), g6(r.week), g6(r.acct.to_date_net), r.closed, r.wins, g6(r.fees))]
    for row in work_rows(r):
        out.append(''.join(f + ' | ' for f in row))
    for row in trade_rows(r)[0]:
        out.append(''.join(f + ' | ' for f in row))
    return '\n'.join(out) + '\n'


class TradesWindow:
    def __init__(self, main, core, mode):
        import tkinter as tk
        from tkinter import ttk
        from .common import Table, new_root
        self.main = main
        self.roots = data_roots(main)
        self.root = new_root('oca_trades_tk', 'OCA trades')
        self.root.geometry('1400x940')
        bar = ttk.Frame(self.root)
        bar.pack(fill='x', padx=8, pady=8)
        ttk.Label(bar, text='OCA trades', font=('TkDefaultFont', 13, 'bold')).pack(side='left', padx=(0, 12))
        labels = [r.label for r in self.roots]
        self.root_v = tk.StringVar(value=next((r.label for r in self.roots if r.name == core), labels[0]))
        rc = ttk.Combobox(bar, textvariable=self.root_v, values=labels, state='readonly', width=44)
        keep_roots_fresh(self.root, rc, self.roots, main, self.root_v)   # 12/23: new cores with no restart
        rc.pack(side='left', padx=4)
        ttk.Label(bar, text='Mode').pack(side='left', padx=(8, 2))
        self.mode_v = tk.StringVar()
        self.mode_c = ttk.Combobox(bar, textvariable=self.mode_v, state='readonly', width=16)
        self.mode_c.pack(side='left')
        self.chart = tk.Canvas(self.root, background=pal.bg, highlightthickness=0, height=330)
        self.chart.pack(fill='x')
        self.chart.bind('<Configure>', lambda e: self.paint())
        nb = ttk.Notebook(self.root)
        nb.pack(fill='both', expand=True, padx=6, pady=6)
        self.open_t = Table(nb, [('Coin', 120), ('Qty', 140), ('Price now', 110), ('Value', 110), ('Avg buy (est.)', 120),
                                 ('P&L (est.)', 110)])
        self.work_t = Table(nb, [('Coin', 110), ('Side', 60), ('Type', 80), ('Leg', 50), ('Purpose', 80), ('Size', 120),
                                 ('Limit', 100), ('Stop', 100), ('Placed', 160)])
        self.trades_t = Table(nb, [('Day', 95), ('Coin', 110), ('Entry', 90), ('Exit mode', 90), ('Result', 60), ('Net', 90),
                                   ('Net %', 70), ('Fees', 80), ('Cost', 100), ('Avg buy', 100), ('Avg sell', 100), ('Exits', 200)])
        self.days_t = Table(nb, [('Day', 100), ('Trades', 60), ('Wins', 50), ('Win rate', 70), ('Net', 100), ('Fees', 90),
                                 ('Cumulative', 110), ('Note', 400)])
        self.works_t = Table(nb, [('By', 120), ('Which', 200), ('Trades', 70), ('Wins', 60), ('Win rate', 80), ('Net', 110),
                                  ('Per trade', 110), ('Fees', 100)])
        for t, name in ((self.open_t, 'Open positions'), (self.work_t, 'Working orders'), (self.trades_t, 'Round trips'),
                        (self.days_t, 'Days'), (self.works_t, 'What works')):
            nb.add(t.frame, text=name)
        hb = ttk.Frame(self.root)
        hb.pack(fill='x', padx=8, pady=(0, 8))
        b = ttk.Button(hb, text='Trader controls...')
        b.pack(side='left', padx=(0, 10))
        b.bind('<Button-1>', lambda e: actions.day_menu(self.root, e, self.target(), self.reload))
        self.controls = tk.Label(hb, text='', bg=pal.bg, fg=pal.muted)
        self.controls.pack(side='left')
        self.open_t.tree.bind('<Button-3>', self.open_menu)
        self.work_t.tree.bind('<Button-3>', self.work_menu)
        rc.bind('<<ComboboxSelected>>', lambda e: (self.fill_modes(self.mode_v.get()), self.reload()))
        self.mode_c.bind('<<ComboboxSelected>>', lambda e: self.reload())
        self.res = None
        self.fill_modes(mode)
        self.reload(again=True)

    def rootsel(self):
        return next((r for r in self.roots if r.label == self.root_v.get()), self.roots[0])

    def target(self):
        r = self.rootsel()
        return actions.Target(r.root, self.mode_v.get(), 'production' if r.production else 'dev core ' + r.name)

    def fill_modes(self, want):
        try:
            ms = sorted(n for n in os.listdir(self.rootsel().root + '/trading/coinbase')
                        if os.path.isdir(self.rootsel().root + '/trading/coinbase/' + n))
        except OSError:
            ms = []
        self.mode_c.configure(values=ms)
        w = want or 'virtual'
        self.mode_v.set(w if w in ms else (ms[0] if ms else 'virtual'))

    def reload(self, again=False):
        r = self.rootsel()
        self.res = res = load(self.main, r.root, r.name, r.production, self.mode_v.get() or 'virtual')
        a = res.acct
        rows, c = [], []
        for q in a.positions:
            rows.append([q.product, qty(q.qty), price(q.price), money(q.value()) if not isnan(q.value()) else '$nan',
                         price(q.avg_buy), money(q.pnl(), True) if not isnan(q.pnl()) else '$nan'])
            c.append(None if isnan(q.pnl()) else pal.up if q.pnl() >= 0 else pal.down)
        self.open_t.fill(rows, c)
        self.work_t.fill([[o.product, o.side, o.type, o.leg, o.purpose, qty(o.size), price(o.limit), price(o.stop),
                           o.placed_at] for o in a.working])
        rows, c = trade_rows(res)
        self.trades_t.fill(rows, c)
        self.days_t.fill([[d.get('Day', ''), d.get('Trades', ''), d.get('Wins', ''), fmt('%.0f%%', 100 * fnum(d.get('Win_Rate', ''))),
                           money(fnum(d.get('Net', '')), True), money(fnum(d.get('Fees', ''))),
                           money(fnum(d.get('Cumulative', '')), True), d.get('Note', '')] for d in reversed(res.days)])
        self.works_t.fill(work_rows(res))
        self.root.title('OCA trades: ' + r.label + ' ' + self.mode_v.get())
        hc = actions.controls_line(self.target())
        self.controls.configure(text=hc or 'Right click an open position or a working order for its trading actions.',
                                fg=pal.warn if hc else pal.muted)
        self.paint()
        if again:
            self.root.after(10000, lambda: self.reload(True))

    def paint(self):
        r, c = self.res, self.chart
        if r is None:
            return
        c.delete('all')
        W, H = max(600, c.winfo_width()), max(200, c.winfo_height())
        a = r.acct
        cw, y = (W - 16 - 40) // 5, 6
        tn = 0.0 if isnan(a.today_net) else a.today_net
        card(c, 8, y, cw, 96, "Today (the trader's report)", money(tn, True),
             pal.up if tn > 0 else pal.down if tn < 0 else pal.text,
             ['%d trades, %d won' % (a.today_trades, a.today_wins)], pal.live if a.live() else pal.border)
        card(c, 8 + (cw + 10), y, cw, 96, 'Open positions', money(a.open_value()), pal.text,
             ['%d coins, %s est.' % (len(a.positions), money(a.open_pnl(), True))], pal.border)
        card(c, 8 + 2 * (cw + 10), y, cw, 96, 'Working orders', str(len(a.working)), pal.text,
             ['cash ' + money(a.cash) if a.has_account and not isnan(a.cash) else 'no account'], pal.border)
        card(c, 8 + 3 * (cw + 10), y, cw, 96, 'This week', money(r.week, True), pal.up if r.week >= 0 else pal.down,
             ['Monday to now'], pal.border)
        td = 0.0 if isnan(a.to_date_net) else a.to_date_net
        card(c, 8 + 4 * (cw + 10), y, cw, 96, 'All days', money(td, True), pal.up if td >= 0 else pal.down,
             ['%d closed, %d won (%.0f%%)' % (r.closed, r.wins, 100.0 * r.wins / r.closed if r.closed else 0.0),
              'fees ' + money(r.fees)], pal.border)
        top, bot, left, right = 120, H - 24, 70, W - 20
        c.create_text(12, 104, anchor='nw', text='Net by day (bars) and the running total (line)', fill=pal.text,
                      font=('TkDefaultFont', 10, 'bold'))
        if not r.days:
            c.create_text(left, top + 20, anchor='nw', text='No trading days yet.', fill=pal.muted)
            return
        net = [fnum(d.get('Net', '')) for d in r.days]
        cum = [fnum(d.get('Cumulative', '')) for d in r.days]
        lo, hi = min([0.0] + net + cum), max([0.0] + net + cum)
        if hi - lo < 1:
            hi = lo + 1

        def Y(v):
            return bot - int((v - lo) / (hi - lo) * (bot - top - 10))
        c.create_line(left, Y(0), right, Y(0), fill=pal.border)
        c.create_text(4, Y(hi) - 6, anchor='nw', text=money(hi), fill=pal.muted, font=('TkDefaultFont', 8))
        c.create_text(4, Y(lo) - 6, anchor='nw', text=money(lo), fill=pal.muted, font=('TkDefaultFont', 8))
        n = len(r.days)
        bw = max(4, min(40, (right - left) // max(1, n) - 6))

        def X(i):
            return left + int((i + 0.5) * (right - left) / max(1, n))
        for i in range(n):
            col = pal.up if net[i] >= 0 else pal.down
            y0, y1 = Y(0), Y(net[i])
            c.create_rectangle(X(i) - bw // 2, min(y0, y1), X(i) + bw // 2, min(y0, y1) + max(1, abs(y1 - y0)),
                               outline=col, fill=col)
            if n <= 31:
                c.create_text(X(i) - 14, bot + 4, anchor='nw', text=r.days[i].get('Day', '')[5:], fill=pal.muted,
                              font=('TkDefaultFont', 8))
        pts = []
        for i in range(n):
            pts += [X(i), Y(cum[i])]
        if len(pts) >= 4:
            c.create_line(*pts, fill=pal.accent, width=2)
        for i in range(n):
            c.create_oval(X(i) - 3, Y(cum[i]) - 3, X(i) + 3, Y(cum[i]) + 3, outline=pal.accent, fill=pal.accent)

    def open_menu(self, e):
        i = self.open_t.row_at(e)
        if 0 <= i < len(self.res.acct.positions):
            actions.coin_menu(self.root, e, self.target(), self.res.acct.positions[i].product, True, '', self.reload)

    def work_menu(self, e):
        i = self.work_t.row_at(e)
        if 0 <= i < len(self.res.acct.working):
            o = self.res.acct.working[i]
            held = any(q.product == o.product for q in self.res.acct.positions)
            actions.coin_menu(self.root, e, self.target(), o.product, held, o.client_id if o.purpose == 'entry' else '',
                              self.reload)


def main(argv=None):
    o = parse_args(sys.argv[1:] if argv is None else argv,
                   'usage: trades_app [--data DIR] [--core NAME] [--mode MODE] [--dump]', ('data', 'core', 'mode'))
    data = o['data'] or main_root()
    mode = o['mode'] or 'virtual'
    if o['dump']:
        sys.stdout.write(dump_text(data, o['core'], mode))
        return 0
    TradesWindow(data, o['core'], mode).root.mainloop()
    return 0


if __name__ == '__main__':
    sys.exit(main())
