# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA model outputs in one window (Tk; oca_prod cpp/oca_models carried over). Read only, except the CIP
regression controls on its tab (db/regression/cip/human.json, recorded in db/monitor/human_actions.jsonl).

    python3 -m oca_monitor.models_app [--data DIR] [--core NAME] [--tab NAME] [--dump]

Tabs: CIP day trade top 10, CIP candidates, Gainers (1 h / 4 h / 24 h), Peak hours, Market, TAM top 10, TAM plans,
FAM top 10, FAM plans, Validation, Regression (CIP and trader corrections), News (today's items). Each tab is the
model's own output file as a table: click a column to sort, type to filter. A row's every field shows on the right
with the coin's hourly prices of the last 7 days and the row's levels. Reloads when a file changes (every 10 s).
--dump prints the same as oca_models --dump.
"""

from __future__ import annotations

import datetime
import os
import sys
import time

from . import actions
from .cockpit_app import parse_args
from .common import (age_text, data_roots, dump, dump_indent, et_day, et_now_text, fnum, jstr, main_root, mtime_of,
                     pal, parse_line, price, read_csv, read_json, read_text, keep_roots_fresh)

SOURCES = [
    ('CIP day trade', 'screeners/cip/reports/cip_daytrade_top10.csv', 'csv', '', 'the day trade top 10 the trader buys from'),
    ('CIP candidates', 'screeners/cip/reports/cip_candidates.csv', 'csv', '', 'every analyzed coin with its CIP score'),
    ('Gainers 1h', 'screeners/cip/reports/cip_gainers_1h.csv', 'csv', '', ''),
    ('Gainers 4h', 'screeners/cip/reports/cip_gainers_4h.csv', 'csv', '', ''),
    ('Gainers 24h', 'screeners/cip/reports/cip_gainers_24h.csv', 'csv', '', ''),
    ('Peak hours', 'screeners/cip/reports/cip_peak_hours.csv', 'csv', '', ''),
    ('Market', 'screeners/cip/reports/cip_market.json', 'json_kv', '', 'the CIP market read (regime, breadth)'),
    ('TAM top 10', 'screeners/tam/reports/tam_top10.csv', 'csv', '', ''),
    ('TAM plans', 'screeners/tam/reports/tam_plans.json', 'json_list', 'active', 'the open TAM plans'),
    ('FAM top 10', 'screeners/fam/reports/fam_top10.csv', 'csv', '', ''),
    ('FAM plans', 'screeners/fam/reports/fam_plans.json', 'json_list', 'active', 'the open FAM plans'),
    ('Validation', 'screeners/cip/validation/cip_confidence.json', 'json_kv', '', 'how the CIP picks did (confidence, calibration)'),
    ('Regression CIP', 'var/oca_regression/cip/corrections.json', 'json_kv', '', 'the bounded corrections of the CIP picks'),
    ('Regression trader', 'var/oca_regression/trader/corrections.json', 'json_kv', '', 'the bounded corrections of the trader'),
    ('News', 'var/oca_news/@TODAY@.jsonl', 'jsonl', '', "today's crypto news items"),
]


class Table:
    def __init__(self):
        self.cols, self.rows = [], []
        self.mtime = -1
        self.path = self.error = ''


def cell(v) -> str:
    if v is None:
        return ''
    if isinstance(v, str):
        return v
    if isinstance(v, float):
        return '%.10g' % v
    return dump(v)


def _cut(text, n):
    b = text.encode('utf-8')
    return text if len(b) <= n else b[:n].decode('utf-8', 'replace')


def load_table(src, root, today):
    tab, path, kind, list_key, _note = src
    t = Table()
    t.path = root + '/' + path.replace('@TODAY@', today, 1)
    t.mtime = mtime_of(t.path)
    if t.mtime < 0:
        t.error = 'no file yet: ' + t.path
        return t
    if kind == 'csv':
        try:
            with open(t.path, encoding='utf-8', errors='replace', newline='') as f:
                head = f.read().split('\n', 1)[0]
        except OSError:
            head = ''
        if head:
            cur, q = '', False
            for ch in head + ',':
                if ch == '"':
                    q = not q
                elif ch == ',' and not q:
                    t.cols.append(cur)
                    cur = ''
                elif ch != '\r':
                    cur += ch
        for r in read_csv(t.path):
            t.rows.append([r.get(c, '') for c in t.cols])
        return t

    def add_rows(items):
        for it in items:
            if isinstance(it, dict):
                for k in sorted(it):
                    if k not in t.cols:
                        t.cols.append(k)
        for it in items:
            t.rows.append([cell(it[c]) if isinstance(it, dict) and c in it else '' for c in t.cols])
    if kind == 'jsonl':
        items = []
        for line in read_text(t.path).split('\n'):
            try:
                items.append(parse_line(line))
            except ValueError:
                pass
        items.reverse()
        add_rows(items)
        return t
    d = read_json(t.path)
    if d is None:
        t.error = 'unreadable: ' + t.path
        return t
    if kind == 'json_list':
        lst = d if not list_key else (d[list_key] if isinstance(d, dict) and list_key in d else None)
        items = []
        if isinstance(lst, list):
            items = list(lst)
        elif isinstance(lst, dict):
            for k in sorted(lst):
                x = lst[k]
                if isinstance(x, dict) and 'key' not in x:
                    x = dict(x, key=k)
                items.append(x)
        add_rows(items)
        return t
    t.cols = ['Key', 'Value']

    def walk(k, v, depth):
        if isinstance(v, dict) and depth < 2:
            for kk in sorted(v):
                walk(kk if not k else k + '.' + kk, v[kk], depth + 1)
        else:
            s = cell(v)
            if len(s.encode('utf-8')) > 400:
                s = _cut(s, 400) + '...'
            t.rows.append([k, s])
    walk('', d, 0)
    return t


def row_coin(t, r):
    for k in ('Product', 'product', 'product_id', 'Coin', 'key'):
        for i, c in enumerate(t.cols):
            if c == k and i < len(r) and '-' in r[i]:
                return r[i]
    for i, c in enumerate(t.cols):
        if c == 'products' and i < len(r):
            try:
                import json
                a = json.loads(r[i])
                if isinstance(a, list) and a and isinstance(a[0], str):
                    return a[0]
            except ValueError:
                pass
    return ''


def row_levels(t, r):
    out = []
    for i, c in enumerate(t.cols):
        if i >= len(r):
            break
        lw = c.lower()
        stop = 'stop' in lw and 'rule' not in lw and 'time' not in lw
        target = 'target' in lw or (lw.startswith('sell_') and 'part' not in lw and 'eta' not in lw and 'hit' not in lw)
        entry = (lw == 'entry' or 'buy_start' in lw or 'add_price' in lw or lw in ('entry_low', 'entry_high', 'average_entry')
                 or (lw.startswith('add_') and 'weight' not in lw and 'filled' not in lw))
        if not (stop or target or entry):
            continue
        v = fnum(r[i])
        if not v > 0:
            continue
        out.append((c, v, pal.down if stop else pal.up if target else pal.accent))
    return out


def hourly_closes(main, coin, now):
    out = []
    for back in range(7, -1, -1):
        day = et_day(now - back * 86400)
        for line in read_text(main + '/var/oca_market/candles/ONE_HOUR/' + day + '/' + coin + '.jsonl').split('\n'):
            try:
                c = parse_line(line)
            except ValueError:
                continue
            st = jstr(c, 'start')
            close = c.get('close') if isinstance(c, dict) else None
            if len(st) < 19 or not isinstance(close, (int, float)) or isinstance(close, bool):
                continue
            try:
                t = int(datetime.datetime(int(st[0:4]), int(st[5:7]), int(st[8:10]), int(st[11:13]), int(st[14:16]),
                                          tzinfo=datetime.timezone.utc).timestamp())
            except ValueError:
                continue
            if not out or t > out[-1][0]:
                out.append((t, float(close)))
    return out


def dump_text(data, core, tab):
    root = data
    for d in data_roots(data):
        if d.name == core:
            root = d.root
    today = et_day(int(time.time()))
    out = []
    for s in SOURCES:
        if tab and s[0] != tab:
            continue
        t = load_table(s, root, today)
        out.append('== %s: %s' % (s[0], t.error if t.error else '%d rows, %d columns (%s)' % (len(t.rows), len(t.cols), t.path)))
        if t.rows:
            coin = row_coin(t, t.rows[0])
            lv = row_levels(t, t.rows[0])
            n = len(hourly_closes(data, coin, int(time.time()))) if coin else 0
            out.append('   first row coin %s, %d levels, %d hourly prices' % (coin or '-', len(lv), n))
    return '\n'.join(out) + '\n'


def _strtod_whole(v):
    try:
        return float(v), bool(v) and v.strip() == v
    except ValueError:
        return 0.0, False


class Page:
    def __init__(self, nb, src, window):
        import tkinter as tk
        from tkinter import ttk
        self.src, self.w = src, window
        self.frame = ttk.Frame(nb)
        bar = ttk.Frame(self.frame)
        bar.pack(fill='x', padx=6, pady=6)
        self.info = ttk.Label(bar, text='')
        self.info.pack(side='left', fill='x', expand=True)
        self.filter_v = tk.StringVar()
        e = ttk.Entry(bar, textvariable=self.filter_v, width=28)
        e.pack(side='right')
        ttk.Label(bar, text='filter').pack(side='right', padx=4)
        self.filter_v.trace_add('write', lambda *a: self.show())
        self.reg = None
        if src[0] == 'Regression CIP':
            self.reg = RegressionBar(self.frame)
        pw = ttk.PanedWindow(self.frame, orient='horizontal')
        pw.pack(fill='both', expand=True)
        lf = ttk.Frame(pw)
        self.tree = ttk.Treeview(lf, show='headings', selectmode='browse')
        ys = ttk.Scrollbar(lf, orient='vertical', command=self.tree.yview)
        xs = ttk.Scrollbar(lf, orient='horizontal', command=self.tree.xview)
        self.tree.configure(yscrollcommand=ys.set, xscrollcommand=xs.set)
        self.tree.grid(row=0, column=0, sticky='nsew')
        ys.grid(row=0, column=1, sticky='ns')
        xs.grid(row=1, column=0, sticky='ew')
        lf.rowconfigure(0, weight=1)
        lf.columnconfigure(0, weight=1)
        pw.add(lf, weight=3)
        rf = ttk.Frame(pw)
        self.chart = tk.Canvas(rf, background=pal.surface, highlightthickness=0, height=240, width=500)
        self.chart.pack(fill='x', padx=4, pady=4)
        self.detail = tk.Text(rf, font=('TkFixedFont', 9), wrap='none', height=20)
        self.detail.pack(fill='both', expand=True, padx=4, pady=4)
        pw.add(rf, weight=1)
        self.tree.bind('<<TreeviewSelect>>', lambda e: self.pick())
        self.t = Table()
        self.root_dir = ''
        self.sort, self.asc = -1, True

    def load(self, root, main, today, force):
        if self.reg:
            self.reg.set_root(root)
        self.main = main
        mt = mtime_of(root + '/' + self.src[1].replace('@TODAY@', today, 1))
        if not force and mt == self.t.mtime and root == self.root_dir:
            return
        self.root_dir = root
        self.t = load_table(self.src, root, today)
        cols = [str(i) for i in range(len(self.t.cols))]
        self.tree.configure(columns=cols)
        for i, c in enumerate(self.t.cols):
            self.tree.heading(str(i), text=c, command=lambda k=i: self.sort_by(k))
            self.tree.column(str(i), width=520 if c in ('Value', 'title', 'Reasons') else 110, stretch=False, anchor='w')
        self.show()

    def sort_by(self, k):
        self.asc = not self.asc if k == self.sort else True
        self.sort = k
        self.show()

    def show(self):
        f = self.filter_v.get().lower()
        idx = [i for i, r in enumerate(self.t.rows) if not f or f in (' '.join(r) + ' ').lower()]
        if 0 <= self.sort < len(self.t.cols):
            k = self.sort

            def key(i):
                x = self.t.rows[i][k] if k < len(self.t.rows[i]) else ''
                d, ok = _strtod_whole(x)
                return (0, d, '') if ok else (1, 0.0, x)
            idx.sort(key=key, reverse=not self.asc)
        self.tree.delete(*self.tree.get_children())
        for i in idx:
            vals = []
            for c, v in enumerate(self.t.rows[i]):
                if c > 0:
                    d, ok = _strtod_whole(v)
                    if ok and len(v) > 9 and '.' in v:
                        v = '%.6g' % d
                if len(v) > 200:
                    v = v[:200] + '...'
                vals.append(v)
            self.tree.insert('', 'end', iid=str(i), values=vals)
        if idx:
            self.tree.selection_set(str(idx[0]))
        note = self.src[4] + '.  ' if self.src[4] else ''
        self.info.configure(text=note + (self.t.error if self.t.error else '%d of %d rows from %s, written %s' % (
            len(idx), len(self.t.rows), self.t.path, age_text(-1 if self.t.mtime < 0 else int(time.time()) - self.t.mtime))))

    def pick(self):
        s = self.tree.selection()
        if not s:
            return
        r = self.t.rows[int(s[0])]
        self.detail.delete('1.0', 'end')
        self.detail.insert('end', ''.join('%s: %s\n' % (c, r[i]) for i, c in enumerate(self.t.cols) if i < len(r)))
        coin = row_coin(self.t, r)
        self.paint(coin, hourly_closes(self.main, coin, int(time.time())) if coin else [], row_levels(self.t, r))

    def paint(self, coin, px, lv):
        c = self.chart
        c.delete('all')
        W, H = max(300, c.winfo_width()), max(200, c.winfo_height())
        if not coin:
            c.create_text(10, 10, anchor='nw', text='Pick a row with a coin to see its prices.', fill=pal.muted)
            return
        c.create_text(10, 6, anchor='nw', text=coin + ': hourly closes, last 7 days', fill=pal.text,
                      font=('TkDefaultFont', 10, 'bold'))
        if len(px) < 2:
            c.create_text(10, 30, anchor='nw', text='No hourly prices in the market cache for this coin.', fill=pal.muted)
            return
        lo, hi = min(p for _t, p in px), max(p for _t, p in px)
        for _n, v, _c in lv:
            if lo * 0.5 < v < hi * 2:
                lo, hi = min(lo, v), max(hi, v)
        if hi <= lo:
            hi = lo * 1.01 + 1e-12
        left, right, top, bot = 10, W - 90, 28, H - 20
        t0, t1 = px[0][0], px[-1][0]

        def X(t):
            return left + int((t - t0) / max(1, t1 - t0) * (right - left))

        def Y(v):
            return bot - int((v - lo) / (hi - lo) * (bot - top))
        for n, v, col in lv:
            if lo <= v <= hi:
                c.create_line(left, Y(v), right, Y(v), fill=col, dash=(4, 3))
                c.create_text(right + 4, Y(v) - 6, anchor='nw', text=n + ' ' + price(v), fill=col, font=('TkDefaultFont', 8))
        pts = []
        for t, p in px:
            pts += [X(t), Y(p)]
        c.create_line(*pts, fill=pal.text)
        c.create_text(right + 4, Y(px[-1][1]) - 6, anchor='nw', text=price(px[-1][1]), fill=pal.text, font=('TkDefaultFont', 8))
        c.create_text(right - 60, top - 14, anchor='nw', text=price(hi), fill=pal.muted, font=('TkDefaultFont', 8))
        c.create_text(left, bot + 2, anchor='nw', text=price(lo), fill=pal.muted, font=('TkDefaultFont', 8))


class RegressionBar:
    """The owner's control of the CIP regression corrections (db/regression/cip/human.json and frozen.json)."""

    LABELS = ('Turn on...', 'Turn off...', 'Strength...', 'Freeze this fit...', 'Unfreeze...')
    ACTS = ('regression_on', 'regression_off', 'regression_strength', 'regression_freeze', 'regression_unfreeze')

    def __init__(self, parent):
        import tkinter as tk
        from tkinter import ttk
        self.frame = ttk.Frame(parent)
        self.frame.pack(fill='x', padx=6, pady=(0, 6))
        self.state = tk.Label(self.frame, text='', font=('TkDefaultFont', 10, 'bold'), bg=pal.bg)
        self.state.pack(side='left', fill='x', expand=True)
        for i, lab in enumerate(self.LABELS):
            ttk.Button(self.frame, text=lab, command=lambda k=i: self.act(k)).pack(side='left', padx=2)
        self.root = ''

    def dir(self):
        return self.root + '/db/regression/cip'

    def human(self):
        d = read_json(self.dir() + '/human.json')
        return d if isinstance(d, dict) else {}

    def set_root(self, root):
        self.root = root
        self.show()

    def show(self):
        h = self.human()
        on = h.get('apply', False) is True
        t = 'CIP corrections: ON in the trader' if on else 'CIP corrections: OFF (the trader uses the plan as CIP wrote it)'
        st = h.get('strength')
        if on and isinstance(st, (int, float)) and not isinstance(st, bool) and st < 1:
            t += ', strength %.2f' % st
        if on and h.get('freeze', False) is True:
            t += ', FROZEN fit'
        if h.get('reason'):
            t += ' (' + str(h.get('reason')) + ')'
        self.state.configure(text=t, fg=pal.warn if on else pal.text2)

    def act(self, i):
        from .common import ask_text, tell
        if '/cores/' not in self.root + '/':
            tell(self.frame, 'Not allowed here', "oca_public changes dev cores only: use oca_prod's oca_models for "
                 "production's regression controls.", 'warning')
            return
        h = self.human()
        extra = ''
        if i == 0:
            what = 'Turn the CIP corrections ON: the trader applies the current fit to its plan rows (score and levels) from its next cycle.'
        elif i == 1:
            what = 'Turn the CIP corrections OFF: the trader uses the plan as CIP wrote it.'
        elif i == 2:
            extra = ask_text(self.frame, 'Strength', 'Every correction this fraction of its size: 0 to 1 (1 = as fitted).', 'Next')
            if not extra:
                return
            try:
                v = float(extra)
            except ValueError:
                v = -1
            if not 0 <= v <= 1:
                tell(self.frame, 'Strength', 'A number from 0 to 1.', 'error')
                return
            what = 'Set the strength of the CIP corrections to %g.' % v
        elif i == 3:
            if not os.path.exists(self.root + '/var/oca_regression/cip/corrections.json'):
                tell(self.frame, 'Freeze', 'There is no fit yet to freeze.')
                return
            what = "Freeze today's fit: the trader keeps applying this fit (when on), whatever later fits say."
        else:
            what = 'Unfreeze: the trader applies the newest fit again (when on).'
        reason = ask_text(self.frame, 'Regression corrections', what + '\n\nWhy? (recorded)', 'Do it')
        if not reason:
            return
        if i == 0:
            h['apply'] = True
        if i == 1:
            h['apply'] = False
        if i == 2:
            h['strength'] = float(extra)
        if i == 3:
            text = read_text(self.root + '/var/oca_regression/cip/corrections.json')
            if not text or not actions.write_atomic(self.dir() + '/frozen.json', text):
                tell(self.frame, 'Freeze', 'Could not copy the fit.', 'error')
                return
            h['freeze'] = True
        if i == 4:
            h['freeze'] = False
        h['reason'] = reason
        h['updated'] = et_now_text()
        h['by'] = 'oca_models'
        if not actions.write_atomic(self.dir() + '/human.json', dump_indent(h) + '\n'):
            tell(self.frame, 'Not written', 'Could not write human.json.', 'error')
            return
        actions.record(actions.Target(self.root, '-', ''), {'action': self.ACTS[i], 'reason': reason, 'human': h})
        self.show()


class ModelsWindow:
    def __init__(self, main, core, tab):
        import tkinter as tk
        from tkinter import ttk
        from .common import new_root
        self.main = main
        self.roots = data_roots(main)
        self.root = new_root('oca_models_tk', 'OCA models')
        self.root.geometry('1500x940')
        bar = ttk.Frame(self.root)
        bar.pack(fill='x', padx=8, pady=8)
        ttk.Label(bar, text='OCA models', font=('TkDefaultFont', 13, 'bold')).pack(side='left', padx=(0, 12))
        labels = [r.label for r in self.roots]
        self.root_v = tk.StringVar(value=next((r.label for r in self.roots if r.name == core), labels[0]))
        rc = ttk.Combobox(bar, textvariable=self.root_v, values=labels, state='readonly', width=44)
        keep_roots_fresh(self.root, rc, self.roots, main, self.root_v)   # 12/23: new cores with no restart
        rc.pack(side='left')
        rc.bind('<<ComboboxSelected>>', lambda e: self.reload(True))
        self.nb = ttk.Notebook(self.root)
        self.nb.pack(fill='both', expand=True, padx=6, pady=6)
        self.pages = []
        for s in SOURCES:
            p = Page(self.nb, s, self)
            self.pages.append(p)
            self.nb.add(p.frame, text=s[0])
            if s[0] == tab:
                self.nb.select(len(self.pages) - 1)
        self.reload(True)
        self.tick()

    def tick(self):
        self.root.after(10000, lambda: (self.reload(False), self.tick()))

    def reload(self, force):
        today = et_day(int(time.time()))
        r = next((x for x in self.roots if x.label == self.root_v.get()), self.roots[0])
        for p in self.pages:
            p.load(r.root, self.main, today, force)
        self.root.title('OCA models: ' + r.label)


def main(argv=None):
    o = parse_args(sys.argv[1:] if argv is None else argv,
                   'usage: models_app [--data DIR] [--core NAME] [--tab NAME] [--dump]', ('data', 'core', 'tab'))
    data = o['data'] or main_root()
    if o['dump']:
        sys.stdout.write(dump_text(data, o['core'], o['tab']))
        return 0
    ModelsWindow(data, o['core'], o['tab']).root.mainloop()
    return 0


if __name__ == '__main__':
    sys.exit(main())
