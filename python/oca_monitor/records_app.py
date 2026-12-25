# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The window of the OCA journal, picks and news learning (Tk; oca_prod's oca_journal_app, oca_picks_app and oca_learn
are its C++ twins): a header line and one sortable table a tab, for production or a dev core, a trading mode and a
day (with the days before it). Re-read every 60 seconds. Read only. journal_app.py, picks_app.py and learn_app.py
are the three windows' entry points.
"""

from __future__ import annotations

import sys
import time

from . import records as R
from .cockpit_app import parse_args
from .common import keep_roots_fresh, data_roots, et_day, main_root, pal


def root_of(data, core):
    root = data
    for d in data_roots(data):
        if d.name == core:
            root = d.root
    return root


def load(kind, root, mode, day, days):
    """(header, table spec, object) of one window."""
    if kind == 'journal':
        j = R.journal(root, mode, day, days)
        return R.journal_head(root, mode, R.day_list(day, days), j), R.JOURNAL_TABLES, j
    if kind == 'picks':
        p = R.picks(root, mode, day)
        return R.picks_head(root, mode, day, p), R.PICKS_TABLES, p
    L = R.learning(root, day, days)
    return R.learning_head(root, R.day_list(day, days), L), R.LEARN_TABLES, L


TITLES = {'journal': ('oca_journal_tk', 'OCA journal'), 'picks': ('oca_picks_tk', 'OCA picks'),
          'learn': ('oca_learn_tk', 'OCA news learning')}


class RecordsWindow:
    def __init__(self, kind, main, core, mode, day, days):
        import tkinter as tk
        from tkinter import ttk
        from .common import Table, new_root
        self.kind, self.main, self.days = kind, main, days
        self.roots = data_roots(main)
        cls, title = TITLES[kind]
        self.title = title
        self.root = new_root(cls, title)
        self.root.geometry('1500x900')
        bar = ttk.Frame(self.root)
        bar.pack(fill='x', padx=8, pady=8)
        ttk.Label(bar, text=title, font=('TkDefaultFont', 13, 'bold')).pack(side='left', padx=(0, 12))
        labels = [r.label for r in self.roots]
        self.root_v = tk.StringVar(value=next((r.label for r in self.roots if r.name == core), labels[0]))
        rc = ttk.Combobox(bar, textvariable=self.root_v, values=labels, state='readonly', width=44)
        keep_roots_fresh(self.root, rc, self.roots, main, self.root_v)   # 12/23: new cores with no restart
        rc.pack(side='left', padx=4)
        self.mode_v = tk.StringVar(value=mode or 'virtual')
        if kind != 'learn':
            ttk.Label(bar, text='Mode').pack(side='left', padx=(8, 2))
            mc = ttk.Combobox(bar, textvariable=self.mode_v, values=('virtual', 'virtual_futures', 'virtual_tam',
                                                                    'virtual_fam', 'live_preview', 'live'), width=16)
            mc.pack(side='left')
            mc.bind('<<ComboboxSelected>>', lambda e: self.reload())
        ttk.Label(bar, text='Day').pack(side='left', padx=(8, 2))
        self.day_v = tk.StringVar(value=day)
        de = ttk.Entry(bar, textvariable=self.day_v, width=12)
        de.pack(side='left')
        de.bind('<Return>', lambda e: self.reload())
        if kind != 'picks':
            ttk.Label(bar, text='Days').pack(side='left', padx=(8, 2))
            self.days_v = tk.StringVar(value=str(days))
            sp = ttk.Spinbox(bar, from_=1, to=90, textvariable=self.days_v, width=4, command=self.reload)
            sp.pack(side='left')
            sp.bind('<Return>', lambda e: self.reload())
        ttk.Button(bar, text='Today', command=lambda: (self.day_v.set(et_day(int(time.time()))), self.reload())).pack(side='left', padx=8)
        rc.bind('<<ComboboxSelected>>', lambda e: self.reload())
        self.head = tk.Label(self.root, text='', anchor='w', justify='left', bg=pal.bg, fg=pal.text, wraplength=1400)
        self.head.pack(fill='x', padx=10)
        self.nb = ttk.Notebook(self.root)
        self.nb.pack(fill='both', expand=True, padx=6, pady=6)
        self.tables = []
        _h, spec, _o = load(kind, self.rootsel().root, self.mode_v.get(), day, days)
        for name, cols, _attr in spec:
            t = Table(self.nb, cols)
            self.nb.add(t.frame, text=name)
            self.tables.append(t)
        self.reload(again=True)

    def rootsel(self):
        return next((r for r in self.roots if r.label == self.root_v.get()), self.roots[0])

    def reload(self, again=False):
        try:
            days = int(self.days_v.get()) if self.kind != 'picks' else 1
        except (ValueError, AttributeError):
            days = self.days
        day = self.day_v.get().strip() or et_day(int(time.time()))
        try:
            head, spec, obj = load(self.kind, self.rootsel().root, self.mode_v.get(), day, days)
        except ValueError:
            self.head.configure(text='The day is YYYY-MM-DD.', fg=pal.down)
            return
        self.head.configure(text=head, fg=pal.text)
        for i, (name, _cols, attr) in enumerate(spec):
            rows = getattr(obj, attr)
            colours = None
            if self.kind == 'journal' and attr == 'trades':
                colours = [pal.up if r[4] == 'Win' else pal.down if r[4] == 'Loss' else None for r in rows]
            elif self.kind == 'learn' and attr == 'cases':
                colours = [pal.up if r[8] == 'yes' else pal.muted for r in rows]
            elif self.kind == 'picks' and attr == 'picks':
                colours = [pal.up if r[10] == 'held' else pal.accent if r[10] == 'placed' else
                           pal.muted if r[10].startswith('refused') else None for r in rows]
            self.tables[i].fill(rows, colours)
            self.nb.tab(i, text='%s (%d)' % (name, len(rows)))
        self.root.title('%s: %s %s' % (self.title, self.rootsel().label, day))
        if again:
            self.root.after(60000, lambda: self.reload(True))


def main(kind, argv=None):
    usage = {'journal': 'usage: journal_app [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--days N] [--dump]',
             'picks': 'usage: picks_app [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--dump]',
             'learn': 'usage: learn_app [--data DIR] [--core NAME] [--day YYYY-MM-DD] [--days N] [--dump]'}[kind]
    o = parse_args(sys.argv[1:] if argv is None else argv, usage, ('data', 'core', 'mode', 'day', 'days'))
    data = o['data'] or main_root()
    day = o['day'] or et_day(int(time.time()))
    days = int(o['days'] or (1 if kind == 'picks' else 7))
    mode = o['mode'] or 'virtual'
    if o['dump']:
        head, spec, obj = load(kind, root_of(data, o['core']), mode, day, days)
        sys.stdout.write(R.tables_text(head, spec, obj))
        return 0
    RecordsWindow(kind, data, o['core'], mode, day, days).root.mainloop()
    return 0
