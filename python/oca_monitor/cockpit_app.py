# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA cockpit (Tk): where every OCA account stands and what every trader is doing, in real time (oca_prod
cpp/oca_cockpit carried over). Read only, except the right-click trader actions (actions.py, virtual traders only).

    python3 -m oca_monitor.cockpit_app [--data DIR] [--every SEC] [--dump]

On top: the clock (ET) and how fresh each source is, "Are we making money?", the red alarm lines, one card per
account. Tabs: Positions now, Working orders, Today, Refusals, Round trips, Days, Health. --dump prints the same
as text (equal to oca_cockpit --dump) and exits.
"""

from __future__ import annotations

import sys

from . import actions
from . import cockpit_model as ck
from .common import (M, age_text, card, data_roots, fmt, fnum, isnan, jstr, main_root, num, pal, price, qty,
                     table_text)


def roots_of(main):
    return [ck.Root(d.name, d.root, d.production) for d in data_roots(main)]


def alarms(s):
    out = []
    kills = set()
    for a in s.accounts:
        if a.kill:
            kills.add(('production' if a.production else 'dev ' + a.root_name) + ': ' + a.kill)
    for k in sorted(kills):
        out.append('KILL SWITCH ' + k)
    if isinstance(s.settings_problems, dict):
        for k in sorted(s.settings_problems):
            out.append('SETTINGS ' + k + '.json refused (defaults in use): ' + jstr(s.settings_problems[k], 'error'))
    for m in s.managers:
        if m.state == 'NOT RUNNING':
            out.append('MANAGER ' + m.name + ' not running (heartbeat ' + age_text(m.heartbeat_age) + ')')
    for a in s.accounts:
        if a.errors:
            out.append('%s: %d broker errors today' % (a.label(), a.errors))
    return out


def card_lines(a):
    L = []
    colour = pal.text
    if a.has_summary:
        value = 'today ' + M(a.today_net, True)
        colour = pal.up if a.today_net > 0 else pal.down if a.today_net < 0 else pal.text
        L.append('to date %s, %d won / %d lost' % (M(a.to_date_net, True), a.wins, a.losses))
    elif a.preview():
        value = '%d orders checked' % a.previews
        L.append('live preview: Coinbase checks each order, none is placed')
    elif a.has_account:
        value = 'cash ' + M(a.cash)
        L.append('start ' + M(a.start_cash))
    else:
        value = 'no account yet'
    if a.has_account:
        open_v, pnl = a.open_value(), a.open_pnl()
        L.append('%d open %s%s, %d orders working' % (len(a.positions), M(open_v),
                                                      ' (' + M(pnl, True) + ' est.)' if pnl != 0 else '', len(a.working)))
    if isinstance(a.goal, dict):
        L.append('goal today %s, left %s, %d entries left' % (M(num(a.goal, 'day_target')), M(num(a.goal, 'remaining')),
                                                             int(num(a.goal, 'entries_left'))))
    pulse = ('no trader cycle yet' if a.cycle_age < 0 else 'trader cycle ' + age_text(a.cycle_age) +
             (', no ledger today' if a.ledger_age < 0 else ', ledger ' + age_text(a.ledger_age)))
    if a.cycle_age > 300:
        pulse = 'STALE: ' + pulse
    if a.kill:
        pulse = 'KILLED: ' + a.kill
    L.append(pulse)
    L.append('%d placed, %d filled, %d cancelled, %d refused today' % (a.placed, a.fills, a.cancels,
                                                                       sum(a.refusals.values())))
    return value, colour, L


POS_COLS = [('Account', 220), ('Coin', 120), ('Qty', 120), ('Price now', 100), ('Value', 110), ('Avg buy (est.)', 110),
            ('P&L (est.)', 110)]
ORD_COLS = [('Account', 220), ('Coin', 110), ('Side', 60), ('Type', 80), ('Leg', 50), ('Purpose', 80), ('Size', 100),
            ('Limit', 90), ('Stop', 90), ('Value', 100), ('Placed', 150), ('Status', 80)]
TODAY_COLS = [('Time', 80), ('Account', 200), ('Event', 120), ('Coin', 110), ('What', 760)]
REF_COLS = [('Account', 220), ('Times', 60), ('Reason', 420), ('Coins', 600)]
TRIP_COLS = [('Account', 200), ('Day', 95), ('Coin', 110), ('Entry', 90), ('Exit mode', 90), ('Result', 60),
             ('Net', 90), ('Net %', 70), ('Fees', 80), ('Cost', 100), ('Exits', 200)]
DAY_COLS = [('Account', 220), ('Day', 95), ('Trades', 60), ('Wins', 50), ('Win rate', 70), ('Net', 100), ('Fees', 90),
            ('Cumulative', 100), ('Note', 300)]
HEALTH_COLS = [('Level', 60), ('Area', 260), ('What', 900)]


class Tables:
    def __init__(self):
        for n in ('positions', 'orders', 'today', 'refusals', 'trips', 'days', 'health',
                  'pos_c', 'today_c', 'trips_c', 'health_c', 'pos_ref', 'ord_ref'):
            setattr(self, n, [])


def make_tables(s):
    t = Tables()
    for a in s.accounts:
        tt = actions.Target(a.root, a.mode, 'production' if a.production else 'dev core ' + a.root_name)
        for p in a.positions:
            t.pos_ref.append((tt, p.product, '', True))
            t.positions.append([a.label(), p.product, qty(p.qty), price(p.price), M(p.value()), price(p.avg_buy),
                                M(p.pnl(), True)])
            t.pos_c.append(None if isnan(p.pnl()) else pal.up if p.pnl() >= 0 else pal.down)
        for o in a.working:
            t.ord_ref.append((tt, o.product, o.client_id if o.purpose == 'entry' else '', False))
            at = (0.0 if isnan(o.stop) else o.stop) if isnan(o.limit) else o.limit
            t.orders.append([a.label(), o.product, o.side, o.type, o.leg, o.purpose, qty(o.size), price(o.limit),
                             price(o.stop), M(o.size * at), o.placed_at, o.status])
    evs = []
    for a in s.accounts:
        for e in a.events:
            evs.append((e.time, [e.time, a.label(), e.event, e.product, e.text]))
    evs.sort(key=lambda x: x[0], reverse=True)          # stable: equal times keep their order
    for _t, row in evs:
        t.today.append(row)
        ev = row[2]
        t.today_c.append(pal.muted if ev == 'refused' else pal.accent if ev == 'placed' else pal.up if ev == 'status'
                         else pal.warn if ev == 'flattened' else pal.down if 'error' in ev else None)
    for a in s.accounts:
        rs = sorted(((n, why) for why, n in a.refusals.items()), reverse=True)
        for n, why in rs:
            t.refusals.append([a.label(), str(n), why, ', '.join(sorted(a.refused_products[why]))])
    for a in s.accounts:
        for r in reversed(a.trades):
            g = r.get
            t.trips.append([a.label(), g('Day', ''), g('Product', ''), g('Entry', ''), g('Exit_Mode', ''),
                            g('Result', ''), M(fnum(g('Net', '')), True), fmt('%.2f%%', 100 * fnum(g('Net_Pct', ''))),
                            M(fnum(g('Fees', ''))), M(fnum(g('Cost', ''))), g('Exits', '')])
            t.trips_c.append(pal.up if fnum(g('Net', '')) >= 0 else pal.down)
        for r in reversed(a.days):
            g = r.get
            t.days.append([a.label(), g('Day', ''), g('Trades', ''), g('Wins', ''),
                           fmt('%.0f%%', 100 * fnum(g('Win_Rate', ''))), M(fnum(g('Net', '')), True),
                           M(fnum(g('Fees', ''))), M(fnum(g('Cumulative', '')), True), g('Note', '')])

    def health(lv, area, text):
        t.health.append([lv, area, text])
        t.health_c.append(pal.down if lv == 'FAIL' else pal.warn if lv == 'WARN' else pal.up if lv == 'PASS' else pal.text2)
    if isinstance(s.check, dict) and 'checks' in s.check and isinstance(s.check['checks'], list):
        for c in s.check['checks']:
            health(jstr(c, 'level'), jstr(c, 'area'), jstr(c, 'text'))
    for m in s.managers:
        health('PASS' if m.state == 'running' else 'INFO' if m.state in ('stopped', 'paused') else 'FAIL',
               'manager ' + m.name,
               m.state + ', heartbeat ' + age_text(m.heartbeat_age) +
               ('' if not m.last_job else ', last %s rc %d' % (m.last_job, m.last_rc)) + ('' if not m.why else ' (' + m.why + ')'))
    if isinstance(s.regime, dict):
        r = s.regime
        cfg = jstr(r['config'], 'trader_mode') if 'config' in r else ''
        health('INFO', 'regime', '%s: BTC %s%% under its %d day high, 24 h %s, fear & greed %d %s, trader mode %s' % (
            jstr(r, 'computed_state'), fmt('%.1f', num(r, 'drawdown_pct')), int(num(r, 'high_days')),
            fmt('%+.1f%%', 100 * num(r, 'btc_change_24h')), int(num(r, 'fear_greed')), jstr(r, 'fear_greed_label'), cfg))
    return t


def dump_text(main):
    s = ck.load(roots_of(main))
    out = ['OCA cockpit %s %s; CIP list %s, prices %s (%d coins), process check %s' % (
        s.et_day, s.et_clock, age_text(s.cip_age), age_text(s.prices_age), len(s.prices), age_text(s.check_age)),
        'Are we making money? ' + ck.verdict(s)]
    out += ['!! ' + a for a in alarms(s)]
    for a in s.accounts:
        v, _c, lines = card_lines(a)
        out += ['', '[%s] %s' % (a.label(), v)] + ['   ' + ln for ln in lines]
    t = make_tables(s)
    out += table_text('Positions now', POS_COLS, t.positions, 50)
    out += table_text('Working orders', ORD_COLS, t.orders, 50)
    out += table_text('Today', TODAY_COLS, t.today, 25)
    out += table_text('Refusals', REF_COLS, t.refusals, 25)
    out += table_text('Round trips', TRIP_COLS, t.trips, 15)
    out += table_text('Days', DAY_COLS, t.days, 15)
    out += table_text('Health', HEALTH_COLS, t.health, 80)
    return '\n'.join(out) + '\n'


class CockpitWindow:
    def __init__(self, main, every):
        import tkinter as tk
        from tkinter import ttk
        from .common import Table, new_root
        self.main, self.every = main, max(2, every)
        self.root = new_root('oca_cockpit_tk', 'OCA cockpit')
        self.root.geometry('1500x980')
        self.top = tk.Canvas(self.root, background=pal.bg, highlightthickness=0, height=300)
        self.top.pack(fill='x')
        self.top.bind('<Configure>', lambda e: self.paint())
        self.top.bind('<Button-3>', self.card_menu)
        self.nb = ttk.Notebook(self.root)
        self.nb.pack(fill='both', expand=True, padx=6, pady=6)
        self.lists = {}
        for key, name, cols in (('pos', 'Positions now', POS_COLS), ('ord', 'Working orders', ORD_COLS),
                                ('today', 'Today', TODAY_COLS), ('ref', 'Refusals', REF_COLS),
                                ('trips', 'Round trips', TRIP_COLS), ('days', 'Days', DAY_COLS),
                                ('health', 'Health', HEALTH_COLS)):
            tb = Table(self.nb, cols)
            self.nb.add(tb.frame, text=name)
            self.lists[key] = tb
        self.lists['pos'].tree.bind('<Button-3>', self.pos_menu)
        self.lists['ord'].tree.bind('<Button-3>', self.ord_menu)
        tk.Label(self.root, text='Right click a position or a working order for its trading actions; right click an '
                 'account card for the day\'s (virtual traders only from oca_public).', fg=pal.muted,
                 bg=pal.bg).pack(anchor='w', padx=8, pady=(0, 6))
        self.cards = []
        self.snap = None
        self.tables = None
        self.reload()

    def reload(self):
        self.snap = ck.load(roots_of(self.main))
        t = self.tables = make_tables(self.snap)
        L = self.lists
        L['pos'].fill(t.positions, t.pos_c)
        L['ord'].fill(t.orders)
        L['today'].fill(t.today, t.today_c)
        L['ref'].fill(t.refusals)
        L['trips'].fill(t.trips, t.trips_c)
        L['days'].fill(t.days)
        L['health'].fill(t.health, t.health_c)
        self.nb.tab(0, text='Positions now (%d)' % len(t.positions))
        self.nb.tab(1, text='Working orders (%d)' % len(t.orders))
        self.nb.tab(2, text='Today (%d)' % len(t.today))
        warn = sum(1 for h in t.health if h[0] in ('WARN', 'FAIL'))
        self.nb.tab(6, text='Health (%d need a look)' % warn if warn else 'Health')
        self.root.title('OCA cockpit ' + self.snap.et_clock)
        self.paint()
        self.root.after(self.every * 1000, self.reload)

    def paint(self):
        s = self.snap
        c = self.top
        if s is None:
            return
        c.delete('all')
        W = max(400, c.winfo_width())
        c.create_text(12, 8, anchor='nw', text='OCA cockpit', fill=pal.text, font=('TkDefaultFont', 14, 'bold'))
        clock = '%s   CIP list %s   prices %s   process check %s' % (s.et_clock, age_text(s.cip_age),
                                                                       age_text(s.prices_age), age_text(s.check_age))
        if isinstance(s.regime, dict):
            clock += '   regime %s (BTC %s%% under its high, fear & greed %d)' % (
                jstr(s.regime, 'computed_state'), fmt('%.1f', num(s.regime, 'drawdown_pct')), int(num(s.regime, 'fear_greed')))
        c.create_text(170, 14, anchor='nw', text=clock, fill=pal.text2, font=('TkDefaultFont', 9))
        v = ck.verdict(s)
        c.create_text(12, 40, anchor='nw', text='Are we making money?  ' + v,
                      fill=pal.warn if 'NOT TRADING' in v else pal.text, font=('TkDefaultFont', 10, 'bold'))
        best, bn = '', -1e18
        for a in s.accounts:
            if a.has_summary and not isnan(a.to_date_net) and a.to_date_net > bn:
                bn, best = a.to_date_net, a.label()
        if best:
            c.create_text(12, 62, anchor='nw', text='Best account to date: ' + best + ' ' + M(bn, True),
                          fill=pal.up if bn >= 0 else pal.down, font=('TkDefaultFont', 9))
        y = 84
        for al in alarms(s):
            c.create_text(12, y, anchor='nw', text=al, fill=pal.live, font=('TkDefaultFont', 10, 'bold'))
            y += 20
        cols = max(1, (W - 16) // 330)
        cw = (W - 16 - (cols - 1) * 10) // cols
        self.cards = []
        for i, a in enumerate(s.accounts):
            x, yy = 8 + (i % cols) * (cw + 10), y + 4 + (i // cols) * 152
            value, colour, lines = card_lines(a)
            frame = pal.live if a.live() else pal.warn if a.preview() else pal.down if a.kill else pal.border
            hc = actions.controls_line(actions.Target(a.root, a.mode, ''))
            if hc:
                lines.insert(0, hc)
            card(c, x, yy, cw, 144, ('REAL MONEY  ' if a.live() else '') + a.label(), value, colour, lines, frame)
            self.cards.append((x, yy, x + cw, yy + 144))
        rows = (len(s.accounts) + cols - 1) // cols
        want = 96 + len(alarms(s)) * 20 + rows * 152
        if int(c.cget('height')) != want:
            c.configure(height=want)

    def card_menu(self, e):
        for i, (x0, y0, x1, y1) in enumerate(self.cards):
            if x0 <= e.x <= x1 and y0 <= e.y <= y1 and i < len(self.snap.accounts):
                a = self.snap.accounts[i]
                actions.day_menu(self.root, e, actions.Target(a.root, a.mode, 'production' if a.production else
                                                              'dev core ' + a.root_name), self.reload_now)
                return

    def pos_menu(self, e):
        i = self.lists['pos'].row_at(e)
        if 0 <= i < len(self.tables.pos_ref):
            t, coin, _o, _h = self.tables.pos_ref[i]
            actions.coin_menu(self.root, e, t, coin, True, '', self.reload_now)

    def ord_menu(self, e):
        i = self.lists['ord'].row_at(e)
        if 0 <= i < len(self.tables.ord_ref):
            t, coin, order, _h = self.tables.ord_ref[i]
            held = any(p[1] == coin and p[0].root == t.root and p[0].mode == t.mode for p in self.tables.pos_ref)
            actions.coin_menu(self.root, e, t, coin, held, order, self.reload_now)

    def reload_now(self):
        self.snap = ck.load(roots_of(self.main))
        self.tables = make_tables(self.snap)
        self.paint()


def parse_args(argv, usage, names, flags=('dump',)):
    """--name VALUE / --name=VALUE options and --flag switches, the C++ windows' command line."""
    out = {n: '' for n in names}
    out.update({f: False for f in flags})
    i = 0
    while i < len(argv):
        a = argv[i]
        hit = False
        for n in names:
            if a == '--' + n and i + 1 < len(argv):
                out[n] = argv[i + 1]
                i += 1
                hit = True
            elif a.startswith('--' + n + '='):
                out[n] = a[len(n) + 3:]
                hit = True
        if not hit:
            f = a[2:] if a.startswith('--') else ''
            if f in flags:
                out[f] = True
            elif a in ('-h', '--help'):
                print(usage)
                sys.exit(0)
        i += 1
    return out


def main(argv=None):
    o = parse_args(sys.argv[1:] if argv is None else argv, 'usage: cockpit_app [--data DIR] [--every SEC] [--dump]',
                   ('data', 'every'))
    data = o['data'] or main_root()
    if o['dump']:
        sys.stdout.write(dump_text(data))
        return 0
    w = CockpitWindow(data, int(o['every'] or 10))
    w.root.mainloop()
    return 0


if __name__ == '__main__':
    sys.exit(main())
