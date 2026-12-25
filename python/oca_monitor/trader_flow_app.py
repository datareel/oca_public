# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA trader flow (Tk): one trader's day, live, one lane per coin (oca_prod cpp/oca_trader_flow carried over).
Read only, except the right-click trader actions (actions.py, virtual traders only).

    python3 -m oca_monitor.trader_flow_app [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--at HH:MM] [--dump]

Header: the account and day, the last trader cycle, the goal, the counts. A lane per coin: state (Held, Exiting,
Working, Closed, Cancelled, Refused), entry and exit mode, held, average buy, the day's net, the last refusal; its
00:00-24:00 ET timeline with the 5 minute price line, the plan levels, buys and sells placed (hollow) and filled
(solid), cancels (x), refusals (grey ticks), downtrend flags (amber) and the flatten. Click a lane to filter the
event log to that coin. The slider replays the day up to any minute; Live follows the ledger (every 5 seconds).
--dump prints the same as oca_trader_flow --dump.
"""

from __future__ import annotations

import sys
import time

from oca_common import clock

from . import actions
from . import flow_model as fl
from .cockpit_app import parse_args
from .common import keep_roots_fresh, data_roots, et_day, isnan, main_root, money, num, pal, price, qty, read_text

LANE_H, INFO_W = 92, 300


def today():
    return et_day(int(time.time()))


def g6(v) -> str:
    """std::cout of a double (the default %g, 6 digits)."""
    return '%g' % v


def dump_text(main, core, mode, day, at):
    root = main
    for d in data_roots(main):
        if d.name == core:
            root = d.root
    d = fl.load(main, root, mode or 'virtual', day or today(), today(), at)
    out = ['OCA trader flow %s: %d cycles, %d coins, %d events' % (d.path, d.cycles, len(d.lanes), len(d.events))]
    if isinstance(d.goal, dict):
        out.append('goal: day target %s, left %s' % (g6(num(d.goal, 'day_target')), g6(num(d.goal, 'remaining'))))
    for ln in d.lanes:
        out.append('%s | %s | entry %s exit %s | %d placed, %d filled, %d cancelled, %d refused | held %s avg buy %s '
                   'net %s | %d prices, %d marks' % (
                       ln.product, ln.state, ln.entry_mode, ln.exit_mode, ln.placed, ln.fills, ln.cancels, ln.refusals,
                       g6(ln.held), price(ln.avg_buy()), '-' if isnan(ln.net) else money(ln.net, True), len(ln.prices),
                       len(ln.marks)))
    return '\n'.join(out) + '\n'


def at_of(text) -> int:
    try:
        hh, mm = clock.parse_hhmm(text)
    except (ValueError, TypeError):
        return -1
    return (hh * 60 + mm) * 60 + 59


class FlowWindow:
    def __init__(self, main, core, mode, day, at):
        import tkinter as tk
        from tkinter import ttk
        from .common import Table, new_root
        self.main = main
        self.roots = data_roots(main)
        self.root = new_root('oca_trader_flow_tk', 'OCA trader flow')
        self.root.geometry('1500x960')
        bar = ttk.Frame(self.root)
        bar.pack(fill='x', padx=8, pady=8)
        ttk.Label(bar, text='OCA trader flow', font=('TkDefaultFont', 13, 'bold')).pack(side='left', padx=(0, 12))
        self.root_v = tk.StringVar()
        labels = [r.label for r in self.roots]
        pick = next((r.label for r in self.roots if r.name == core), labels[0])
        self.root_v.set(pick)
        self.root_c = ttk.Combobox(bar, textvariable=self.root_v, values=labels, state='readonly', width=44)
        keep_roots_fresh(self.root, self.root_c, self.roots, main, self.root_v)   # 12/23: new cores with no restart
        self.root_c.pack(side='left', padx=4)
        ttk.Label(bar, text='Mode').pack(side='left', padx=(8, 2))
        self.mode_v = tk.StringVar()
        self.mode_c = ttk.Combobox(bar, textvariable=self.mode_v, state='readonly', width=16)
        self.mode_c.pack(side='left')
        ttk.Label(bar, text='Day').pack(side='left', padx=(8, 2))
        self.day_v = tk.StringVar()
        self.day_c = ttk.Combobox(bar, textvariable=self.day_v, state='readonly', width=12)
        self.day_c.pack(side='left')
        self.live_v = tk.BooleanVar()
        ttk.Checkbutton(bar, text='Live', variable=self.live_v, command=self.on_live).pack(side='left', padx=8)
        b = ttk.Button(bar, text='Trader controls...')
        b.pack(side='left')
        b.bind('<Button-1>', lambda e: actions.day_menu(self.root, e, self.target(), self.reload))
        self.head = tk.Label(self.root, text='', anchor='w', justify='left', bg=pal.bg, fg=pal.text)
        self.head.pack(fill='x', padx=10)
        sl = ttk.Frame(self.root)
        sl.pack(fill='x', padx=10)
        ttk.Label(sl, text='Replay to').pack(side='left')
        self.slider = tk.Scale(sl, from_=0, to=1439, orient='horizontal', showvalue=False, command=self.on_slide)
        self.slider.set(1439)
        self.slider.pack(side='left', fill='x', expand=True)
        self.at_l = ttk.Label(sl, text='all day', width=8)
        self.at_l.pack(side='left')
        pw = ttk.PanedWindow(self.root, orient='vertical')
        pw.pack(fill='both', expand=True, padx=6, pady=6)
        lf = ttk.Frame(pw)
        self.canvas = tk.Canvas(lf, background=pal.bg, highlightthickness=0)
        ys = ttk.Scrollbar(lf, orient='vertical', command=self.canvas.yview)
        self.canvas.configure(yscrollcommand=ys.set)
        self.canvas.pack(side='left', fill='both', expand=True)
        ys.pack(side='right', fill='y')
        pw.add(lf, weight=3)
        self.log = Table(pw, [('Time', 80), ('Event', 130), ('Coin', 110), ('What', 1100)])
        pw.add(self.log.frame, weight=1)
        self.canvas.bind('<Button-1>', self.on_click)
        self.canvas.bind('<Button-3>', self.on_menu)
        self.canvas.bind('<Configure>', lambda e: self.paint())
        self.picked = ''
        self.data = None
        self._slide_quiet = False
        self.root_c.bind('<<ComboboxSelected>>', lambda e: (self.fill_modes(self.mode_v.get()), self.fill_days(''), self.reload()))
        self.mode_c.bind('<<ComboboxSelected>>', lambda e: (self.fill_days(''), self.reload()))
        self.day_c.bind('<<ComboboxSelected>>', lambda e: (self.live_v.set(self.day_v.get() == today()),
                                                          self._set_slider(1439), self.reload()))
        self.fill_modes(mode)
        self.fill_days(day)
        if at >= 0:
            self._set_slider(at // 60)
            self.live_v.set(False)
        else:
            self.live_v.set(self.day_v.get() == today())
        self.reload()
        self.tick()

    def rootsel(self):
        for r in self.roots:
            if r.label == self.root_v.get():
                return r
        return self.roots[0]

    def target(self):
        r = self.rootsel()
        return actions.Target(r.root, self.mode_v.get(), 'production' if r.production else 'dev core ' + r.name)

    def fill_modes(self, want):
        ms = fl.modes(self.rootsel().root)
        self.mode_c.configure(values=ms)
        w = want or 'virtual'
        self.mode_v.set(w if w in ms else (ms[0] if ms else ''))

    def fill_days(self, want):
        ds = fl.days(self.rootsel().root, self.mode_v.get())
        if today() not in ds:
            ds.insert(0, today())
        self.day_c.configure(values=ds)
        w = want or today()
        self.day_v.set(w if w in ds else ds[0])

    def _set_slider(self, v):
        self._slide_quiet = True
        self.slider.set(v)
        self._slide_quiet = False

    def on_slide(self, _v):
        if self._slide_quiet or self.data is None:
            return
        self.live_v.set(False)
        self.reload()

    def on_live(self):
        if self.live_v.get():
            self._set_slider(1439)
        self.reload()

    def tick(self):
        if self.live_v.get():
            self.reload()
        self.root.after(5000, self.tick)

    def reload(self):
        sv = int(self.slider.get())
        upto = -1 if self.live_v.get() or sv >= 1439 else sv * 60 + 59
        r = self.rootsel()
        mode, day = self.mode_v.get(), self.day_v.get() or today()
        self.data = d = fl.load(self.main, r.root, mode, day, today(), upto)
        self.at_l.configure(text='all day' if upto < 0 else '%02d:%02d' % (sv // 60, sv % 60))
        g = d.goal
        h = ('LIVE (real money)  ' if mode == 'live' else '') + r.label + ', ' + mode + ', ' + day + ':  %d cycles' % d.cycles
        if d.last_cycle_sec >= 0:
            h += ', last %02d:%02d' % (d.last_cycle_sec // 3600, (d.last_cycle_sec // 60) % 60)
        if isinstance(g, dict):
            h += ('   goal: day target %s, today %s, left %s, %d entries left, risk a trade %s' % (
                money(num(g, 'day_target')), money(num(g, 'today_pnl'), True), money(num(g, 'remaining')),
                int(num(g, 'entries_left')), money(num(g, 'risk_per_trade'))))
        kill = read_text(r.root + '/trading/KILL')
        if kill:
            h += '   KILL SWITCH: ' + kill[:120]
        hc = actions.controls_line(self.target())
        if hc:
            h += '   ' + hc
        self.head.configure(text=h, fg=pal.down if kill else pal.live if mode == 'live' else pal.text)
        self.upto = upto
        self.paint()
        self.fill_log()
        self.root.title('OCA trader flow: ' + mode + ' ' + day)

    def fill_log(self):
        rows, colours = [], []
        for e in reversed(self.data.events):
            if len(rows) >= 3000:
                break
            if self.picked and e.product != self.picked:
                continue
            rows.append([e.time, e.event, e.product, e.text])
            colours.append(pal.muted if e.event == 'refused' else pal.accent if e.event == 'placed' else
                           pal.up if e.event == 'status' else pal.down if 'error' in e.event else None)
        self.log.fill(rows, colours)

    def X(self, sec, w):
        return INFO_W + int(sec / 86400.0 * (w - INFO_W - 12))

    def paint(self):
        c, d = self.canvas, self.data
        if d is None:
            return
        c.delete('all')
        W = max(600, c.winfo_width())
        n = len(d.lanes)
        for h in range(0, 25, 2):
            x = self.X(h * 3600, W)
            c.create_line(x, 18, x, 30 + n * LANE_H, fill=pal.border)
            c.create_text(x - 14, 2, anchor='nw', text='%02d:00' % (h % 24), fill=pal.muted, font=('TkDefaultFont', 8))
        if self.upto >= 0:
            x = self.X(self.upto, W)
            c.create_line(x, 18, x, 30 + n * LANE_H, fill=pal.accent, width=2)
        y = 22
        for ln in d.lanes:
            pick = ln.product == self.picked
            c.create_rectangle(4, y, W - 6, y + LANE_H - 6, outline=pal.accent if pick else pal.border,
                               width=2 if pick else 1, fill=pal.surface)
            sc = {'Held': pal.up, 'Exiting': pal.warn, 'Working': pal.accent, 'Closed': pal.text2}.get(ln.state, pal.muted)
            c.create_text(12, y + 4, anchor='nw', text=ln.product + '   ' + ln.state, fill=sc, font=('TkDefaultFont', 10, 'bold'))
            a = ('entry ' + ln.entry_mode if ln.entry_mode else '') + (', exit ' + ln.exit_mode if ln.exit_mode else '')
            b = '%d placed, %d filled, %d cancelled, %d refused' % (ln.placed, ln.fills, ln.cancels, ln.refusals)
            cc = ('held ' + qty(ln.held) + ', ' if ln.held > 0 else '') + 'avg buy ' + price(ln.avg_buy()) + \
                 ('' if isnan(ln.net) else ', net ' + money(ln.net, True))
            for i, (txt, col) in enumerate(((a or 'no entry mode', pal.text2), (b, pal.text2),
                                            (cc, pal.text2 if isnan(ln.net) else pal.up if ln.net >= 0 else pal.down))):
                c.create_text(12, y + 24 + 15 * i, anchor='nw', text=txt, fill=col, font=('TkDefaultFont', 9), width=INFO_W - 20)
            if ln.last_refusal:
                c.create_text(12, y + 69, anchor='nw', text='refused: ' + ln.last_refusal, fill=pal.muted,
                              font=('TkDefaultFont', 8), width=INFO_W - 20)
            vals = [p for _s, p in ln.prices] + [m.price for m in ln.marks if not isnan(m.price) and m.price > 0]
            lk = ('Buy_Start', 'Add_Price', 'Stop_Exit', 'Sell_Target_1', 'Sell_Target_2')
            if isinstance(ln.levels, dict):
                vals += [num(ln.levels, k, -1) for k in lk if num(ln.levels, k, -1) > 0]
            lo, hi = (min(vals), max(vals)) if vals else (0, 0)
            top, bot = y + 8, y + LANE_H - 16

            def Y(v):
                return (top + bot) // 2 if hi <= lo else bot - int((v - lo) / (hi - lo) * (bot - top))
            if hi > lo:
                c.create_text(W - 80, top - 6, anchor='nw', text=price(hi), fill=pal.muted, font=('TkDefaultFont', 8))
                c.create_text(W - 80, bot - 6, anchor='nw', text=price(lo), fill=pal.muted, font=('TkDefaultFont', 8))
            if isinstance(ln.levels, dict):
                for k in lk:
                    v = num(ln.levels, k, -1)
                    if v > 0:
                        lc = pal.down if k == 'Stop_Exit' else pal.up if k.startswith('Sell') else pal.accent
                        c.create_line(INFO_W, Y(v), W - 12, Y(v), fill=lc, dash=(4, 3))
            pts = []
            for s, p in ln.prices:
                pts += [self.X(s, W), Y(p)]
            if len(pts) >= 4:
                c.create_line(*pts, fill=pal.text2)
            for m in ln.marks:
                x, my = self.X(m.sec, W), bot if isnan(m.price) else Y(m.price)
                if m.kind in ('buy_placed', 'sell_placed'):
                    c.create_oval(x - 4, my - 4, x + 4, my + 4, outline=pal.accent if m.kind == 'buy_placed' else pal.warn, width=2)
                elif m.kind in ('buy_fill', 'sell_fill'):
                    col = pal.up if m.kind == 'buy_fill' else pal.down
                    c.create_oval(x - 5, my - 5, x + 5, my + 5, outline=col, fill=col)
                elif m.kind == 'cancel':
                    c.create_line(x - 4, my - 4, x + 4, my + 4, fill=pal.muted, width=2)
                    c.create_line(x - 4, my + 4, x + 4, my - 4, fill=pal.muted, width=2)
                elif m.kind == 'refused':
                    c.create_line(x, bot + 2, x, bot + 8, fill=pal.muted)
                elif m.kind == 'gate':
                    c.create_rectangle(x - 2, top, x + 2, top + 6, outline=pal.warn, fill=pal.warn)
                elif m.kind == 'flatten':
                    c.create_line(x, top, x, bot, fill=pal.down, width=2, dash=(2, 2))
                elif m.kind == 'error':
                    c.create_text(x - 2, top, anchor='nw', text='!', fill=pal.live, font=('TkDefaultFont', 10, 'bold'))
            y += LANE_H
        if not d.lanes:
            c.create_text(20, 40, anchor='nw', text='No coin traded or refused yet on this day.' if d.exists else
                          'No ledger for this day.', fill=pal.muted, font=('TkDefaultFont', 10, 'bold'))
        c.configure(scrollregion=(0, 0, W, n * LANE_H + 30))

    def lane_at(self, e):
        uy = int(self.canvas.canvasy(e.y))
        i = (uy - 22) // LANE_H
        return i if uy >= 22 and self.data and 0 <= i < len(self.data.lanes) else -1

    def on_click(self, e):
        i = self.lane_at(e)
        self.picked = '' if i < 0 or self.data.lanes[i].product == self.picked else self.data.lanes[i].product
        self.paint()
        self.fill_log()

    def on_menu(self, e):
        i = self.lane_at(e)
        if i >= 0:
            ln = self.data.lanes[i]
            actions.coin_menu(self.root, e, self.target(), ln.product, ln.held > 0, '', self.reload)


def main(argv=None):
    o = parse_args(sys.argv[1:] if argv is None else argv,
                   'usage: trader_flow_app [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--at HH:MM] [--dump]',
                   ('data', 'core', 'mode', 'day', 'at'))
    data = o['data'] or main_root()
    at = at_of(o['at']) if o['at'] else -1
    if o['dump']:
        sys.stdout.write(dump_text(data, o['core'], o['mode'], o['day'], at))
        return 0
    w = FlowWindow(data, o['core'], o['mode'], o['day'], at)
    w.root.mainloop()
    return 0


if __name__ == '__main__':
    sys.exit(main())
