# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Shared pieces of the OCA Tk windows (oca_prod cpp/ocamon/view_common and cockpit_model's file helpers carried
over): number formats, JSON and CSV readers that give the same text as the C++ windows, the data roots a window
can show (production, each dev core), the colours (light or dark) and small Tk drawing helpers.

The --dump text of every Tk window equals its C++ twin's (automate/tests/monitor_parity.py), so the formats here
follow the C++ printf formats exactly.
"""

from __future__ import annotations

import datetime
import json
import math
import os
import time

from oca_common import clock, paths

NAN = float('nan')


def isnan(v) -> bool:
    return isinstance(v, float) and math.isnan(v)


# ---- JSON with nlohmann's text (keys sorted, no spaces, NaN read as null) ----

def _no_nan(_c):
    return None


def parse_line(line: str):
    return json.loads(line, parse_constant=_no_nan)


def dump(j) -> str:
    """nlohmann json::dump(): keys sorted, no spaces, UTF-8 kept."""
    return json.dumps(j, sort_keys=True, separators=(',', ':'), ensure_ascii=False, allow_nan=False, default=str)


def dump_indent(j, indent=1) -> str:
    return json.dumps(j, sort_keys=True, indent=indent, ensure_ascii=False)


def read_text(p: str) -> str:
    try:
        with open(p, encoding='utf-8', errors='replace') as f:
            return f.read()
    except OSError:
        return ''


def read_json(p: str):
    t = read_text(p)
    if not t:
        return None
    try:
        return json.loads(t, parse_constant=_no_nan)
    except ValueError:
        return None


def mtime_of(p: str) -> int:
    try:
        return int(os.stat(p).st_mtime)
    except OSError:
        return -1


def file_age(p: str, now: int) -> int:
    m = mtime_of(p)
    return -1 if m < 0 else now - m


def _is_num(v) -> bool:
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def num(j, k, d=0.0):
    """cockpit::num / JNum: a number field, else d (bools are not numbers)."""
    if not isinstance(j, dict):
        return d
    v = j.get(k)
    if not _is_num(v):
        return d
    return float(v)


def jstr(j, k) -> str:
    """cockpit::str / JStr: a string field as is, any other value as its JSON text, missing or null as ''."""
    if not isinstance(j, dict) or k not in j or j[k] is None:
        return ''
    v = j[k]
    return v if isinstance(v, str) else dump(v)


def read_csv(p: str):
    """cockpit::read_csv: rows of name -> text; quoted fields with commas and "" handled, blank lines skipped."""
    out, head = [], None
    try:
        f = open(p, encoding='utf-8', errors='replace', newline='')
    except OSError:
        return out
    with f:
        for line in f.read().split('\n'):
            if not line:
                continue
            fields, cur, q, i = [], '', False, 0
            while i < len(line):
                c = line[i]
                if q:
                    if c == '"' and i + 1 < len(line) and line[i + 1] == '"':
                        cur += '"'
                        i += 1
                    elif c == '"':
                        q = False
                    else:
                        cur += c
                elif c == '"':
                    q = True
                elif c == ',':
                    fields.append(cur)
                    cur = ''
                elif c != '\r':
                    cur += c
                i += 1
            fields.append(cur)
            if head is None:
                head = fields
                continue
            out.append({head[i]: fields[i] for i in range(min(len(head), len(fields)))})
    return out


def fnum(s: str) -> float:
    """std::stod of a CSV field (its leading number), 0 when empty or not a number."""
    if not s:
        return 0.0
    try:
        return float(s)
    except ValueError:
        pass
    t = s.strip()
    best = 0.0
    for n in range(len(t), 0, -1):          # stod reads the longest leading number
        try:
            best = float(t[:n])
            return best
        except ValueError:
            continue
    return 0.0


# ---- number formats (view_common.cpp) ----

def fmt(f: str, v) -> str:
    return f % v


def _group(whole: str) -> str:
    out = ''
    for i, ch in enumerate(whole):
        out += ch
        left = len(whole) - i - 1
        if left > 0 and left % 3 == 0:
            out += ','
    return out


def money(v: float, sign: bool = False) -> str:
    a = abs(v)
    if a >= 1000000:
        return '%s$%.2fM' % ('-' if v < 0 else ('+' if sign else ''), a / 1000000)
    d = '%.2f' % a
    whole, frac = d.split('.')
    pre = '-' if (v < 0 and a >= 0.005) else ('+' if (sign and v >= 0.005) else '')
    return '%s$%s.%s' % (pre, _group(whole), frac)


def M(v, sign=False) -> str:
    return '-' if isnan(v) else money(v, sign)


def qty(q: float) -> str:
    if isnan(q):
        return '-'
    if q >= 1000:
        return _group('%.0f' % _cround(q))
    return '%.6g' % q


def _cround(x: float) -> float:
    """C round(): halves away from zero."""
    return math.floor(x + 0.5) if x >= 0 else math.ceil(x - 0.5)


def price(v: float) -> str:
    if isnan(v):
        return '-'
    if v >= 100:
        return '%.2f' % v
    if v >= 1:
        return '%.4f' % v
    if v <= 0:
        return '%g' % v
    return '%.*f' % (min(12, 4 + int(math.ceil(-math.log10(v)))), v)


def age_text(sec: int) -> str:
    if sec < 0:
        return 'never'
    if sec < 120:
        return '%ds ago' % sec
    if sec < 7200:
        return '%dm ago' % (sec // 60)
    if sec < 172800:
        return '%dh ago' % (sec // 3600)
    return '%dd ago' % (sec // 86400)


def cint(v: float) -> int:
    """(int)v in C: toward zero."""
    return int(v)


# ---- time (oca_clock) ----

def et_of(now: int) -> datetime.datetime:
    return clock.to_et(datetime.datetime.fromtimestamp(now, datetime.timezone.utc))


def et_day(now: int) -> str:
    return et_of(now).strftime('%Y-%m-%d')


def et_now_text() -> str:
    return et_of(int(time.time())).strftime('%Y-%m-%dT%H:%M:%S')


# ---- data roots (view_common DataRoots) ----

def main_root() -> str:
    return paths.data_root()


class DataRoot:
    def __init__(self, name, root, label, production=False):
        self.name, self.root, self.label, self.production = name, root, label, production


def data_roots(main: str):
    out = []
    reg = read_json(main + '/cores/registry.json')
    prod = reg.get('production', 'public') if isinstance(reg, dict) else 'public'
    out.append(DataRoot(prod, main, 'production: %s (%s)' % (prod, main), True))
    names = []
    try:
        for n in os.listdir(main + '/cores'):
            if os.path.isdir(main + '/cores/' + n) and os.path.exists(main + '/cores/' + n + '/core.json'):
                names.append(n)
    except OSError:
        pass
    for n in sorted(names):
        if n == prod:
            continue
        c = read_json(main + '/cores/' + n + '/core.json')
        mode = c.get('run_mode', 'virtual') if isinstance(c, dict) else 'virtual'
        out.append(DataRoot(n, main + '/cores/' + n, 'dev core %s (%s)' % (n, mode)))
    return out


def refresh_roots(roots: list, main: str) -> list:
    """The roots read again (owner 12/23/2026: a core added while a window is open shows up with no restart; oca_prod
    view_common KeepRootsFresh's twin): a new core is appended to roots, a core's label follows its core.json (same
    production flag). The order and the roots already listed never change (a core whose folder went stays listed until
    the window closes). Returns [(old label or None, new label)] for each change."""
    changes = []
    for d in data_roots(main):
        i = next((k for k, r in enumerate(roots) if r.name == d.name), None)
        if i is None:
            roots.append(d)
            changes.append((None, d.label))
        elif roots[i].label != d.label and roots[i].production == d.production:
            changes.append((roots[i].label, d.label))
            roots[i].label = d.label
    return changes


def keep_roots_fresh(tkroot, combo, roots: list, main: str, var, every_ms: int = 30000) -> None:
    """Every every_ms, refresh_roots into the window's core picker (combo, its StringVar var): new cores appended,
    renamed labels followed; the selection stays the same core."""
    def tick():
        try:
            for old, new in refresh_roots(roots, main):
                if old is not None and var.get() == old:
                    var.set(new)
            combo.configure(values=[r.label for r in roots])
        except Exception:       # a window closing, a half-written core.json: the next tick tries again
            pass
        tkroot.after(every_ms, tick)
    tkroot.after(every_ms, tick)


def root_of(main: str, core: str) -> str:
    """--core NAME: that core's root (production's name or '' = the main root)."""
    if not core:
        return main
    for d in data_roots(main):
        if d.name == core:
            return d.root
    return main + '/cores/' + core


# ---- colours (view_common Palette) ----

LIGHT = dict(bg='#f6f5f1', surface='#fcfcfb', surface2='#f0efea', border='#e2e0d8', text='#0b0b0b', text2='#52514e',
             muted='#8a8880', accent='#128f8a', up='#0b7a0b', down='#c0392b', warn='#8a5a00', live='#d01010',
             changed='#fff4ce', bad='#ffd6d6')
DARK = dict(bg='#121211', surface='#1a1a19', surface2='#232321', border='#33322f', text='#f0efec', text2='#c3c2b7',
            muted='#8f8e86', accent='#2fc4bd', up='#4cc04c', down='#ef6b5e', warn='#f0c060', live='#ff3b30',
            changed='#4a4010', bad='#5a1e1e')


class Palette:
    def __init__(self):
        self.__dict__.update(LIGHT)

    def load(self, root=None):
        dark = os.environ.get('OCA_THEME') == 'dark'
        if not dark and root is not None:
            try:      # a dark Tk theme: its window background is darker than mid grey
                r, g, b = root.winfo_rgb(root.cget('background'))
                dark = (r + g + b) / 3 < 0x8000
            except Exception:
                dark = False
        self.__dict__.update(DARK if dark else LIGHT)
        return self


pal = Palette()


# ---- Tk helpers (imported lazily so --dump needs no display) ----

ICON_DIR = os.path.join(paths.home(), 'python', 'oca_monitor', 'icons')


def set_icon(win):
    """The OCA coin on the title bar and task bar (oca_prod cpp/ocamon/icons, copied here)."""
    import tkinter as tk
    imgs = []
    for size in (16, 32, 48, 64, 128):
        p = os.path.join(ICON_DIR, 'oca_icon_%d.png' % size)
        if os.path.exists(p):
            try:
                imgs.append(tk.PhotoImage(master=win, file=p))
            except tk.TclError:
                pass
    if imgs:
        win.iconphoto(True, *imgs)
        win._oca_icons = imgs


def _legal_window(win, title, text):
    """A scrolled, read-only text window (NOTICE is too long for a message box)."""
    import tkinter as tk
    from tkinter import ttk
    top = tk.Toplevel(win)
    top.title(title)
    set_icon(top)
    frame = ttk.Frame(top, padding=8)
    frame.pack(fill='both', expand=True)
    box = tk.Text(frame, wrap='word', width=78, height=30)
    bar = ttk.Scrollbar(frame, orient='vertical', command=box.yview)
    box.configure(yscrollcommand=bar.set)
    box.insert('1.0', text)
    box.configure(state='disabled')
    bar.pack(side='right', fill='y')
    box.pack(side='left', fill='both', expand=True)
    ttk.Button(top, text='OK', command=top.destroy).pack(pady=(0, 8))
    top.bind('<Escape>', lambda _e: top.destroy())
    return top


def about_text() -> str:
    version = read_text(os.path.join(paths.home(), 'version.txt')).strip() or '?'
    return ('Open Crypto Analysis (OCA), part of ocacore\n'
            'oca_public version %s\n'
            'Copyright (C) 2022-2026 DataReel Software Development\n\n'
            'This program is free software under the GNU General Public License version 3 or (at your option) '
            'any later version, with the additional terms in NOTICE (Help > Legal Notices). It comes with NO '
            'WARRANTY. The full license is in the LICENSE file and at https://www.gnu.org/licenses/gpl-3.0.html.'
            '\n\nNOT FINANCIAL ADVICE: for data analysis only.' % version)


def add_help_menu(win):
    """A Help menu on a Tk window's menu bar: Legal Notices shows NOTICE (the GNU GPL v3 or later with its section 7
    terms; not financial advice), About OCA the version and copyright (oca_prod view_common AddOcaHelpMenu's twin)."""
    import tkinter as tk
    bar = tk.Menu(win, tearoff=False)
    helpm = tk.Menu(bar, tearoff=False)
    notice = os.path.join(paths.home(), 'NOTICE')
    helpm.add_command(label='Legal Notices', command=lambda: _legal_window(
        win, 'OCA legal notices', read_text(notice) or 'NOTICE not found: %s' % notice))
    helpm.add_command(label='About OCA', command=lambda: _legal_window(win, 'About OCA', about_text()))
    bar.add_cascade(label='Help', menu=helpm)
    win.config(menu=bar)
    win._oca_help_menu = bar
    return bar


def new_root(class_name: str, title: str):
    """A Tk root with its WM_CLASS (the GNOME entry of oca_desktop_files.sh matches it) and the OCA icon."""
    import tkinter as tk
    root = tk.Tk(className=class_name)
    root.title(title)
    pal.load(root)
    root.configure(background=pal.bg)
    set_icon(root)
    add_help_menu(root)
    return root


class Table:
    """A ttk.Treeview report list: columns with widths, rows with an optional colour (cockpit List)."""

    def __init__(self, parent, cols):
        import tkinter as tk
        from tkinter import ttk
        self.frame = ttk.Frame(parent)
        self.tree = ttk.Treeview(self.frame, columns=[str(i) for i in range(len(cols))], show='headings',
                                 selectmode='browse')
        for i, (name, width) in enumerate(cols):
            self.tree.heading(str(i), text=name, command=lambda c=i: self.sort(c))
            self.tree.column(str(i), width=width, stretch=(i == len(cols) - 1), anchor='w')
        ys = ttk.Scrollbar(self.frame, orient='vertical', command=self.tree.yview)
        xs = ttk.Scrollbar(self.frame, orient='horizontal', command=self.tree.xview)
        self.tree.configure(yscrollcommand=ys.set, xscrollcommand=xs.set)
        self.tree.grid(row=0, column=0, sticky='nsew')
        ys.grid(row=0, column=1, sticky='ns')
        xs.grid(row=1, column=0, sticky='ew')
        self.frame.rowconfigure(0, weight=1)
        self.frame.columnconfigure(0, weight=1)
        self.rows = []
        self._sort = None
        self._tags = {}
        del tk

    def _tag(self, colour):
        if not colour:
            return ()
        t = self._tags.get(colour)
        if t is None:
            t = 'c%d' % len(self._tags)
            self._tags[colour] = t
            self.tree.tag_configure(t, foreground=colour)
        return (t,)

    def fill(self, rows, colours=None):
        top = self.tree.yview()[0]
        self.tree.delete(*self.tree.get_children())
        self.rows = rows
        for i, r in enumerate(rows):
            c = colours[i] if colours and i < len(colours) else None
            self.tree.insert('', 'end', iid=str(i), values=list(r), tags=self._tag(c))
        self.tree.yview_moveto(top)

    def selected(self) -> int:
        s = self.tree.selection()
        return int(s[0]) if s else -1

    def row_at(self, event) -> int:
        iid = self.tree.identify_row(event.y)
        if iid:
            self.tree.selection_set(iid)
            return int(iid)
        return -1

    def sort(self, col):
        items = [(self.tree.set(k, str(col)), k) for k in self.tree.get_children('')]

        def key(v):
            t = v[0].replace('$', '').replace(',', '').replace('%', '').replace('+', '')
            try:
                return (0, float(t), '')
            except ValueError:
                return (1, 0.0, v[0])
        rev = self._sort == col
        items.sort(key=key, reverse=rev)
        self._sort = None if rev else col
        for i, (_v, k) in enumerate(items):
            self.tree.move(k, '', i)


def card(canvas, x, y, w, h, label, value, value_colour, lines, frame):
    """view_common Card: a framed box with a small label, a big value and small lines."""
    canvas.create_rectangle(x, y, x + w, y + h, outline=frame, width=1 if frame == pal.border else 2, fill=pal.surface)
    canvas.create_text(x + 10, y + 6, anchor='nw', text=label, fill=pal.muted, font=('TkDefaultFont', 9),
                       width=w - 20)
    canvas.create_text(x + 10, y + 22, anchor='nw', text=value, fill=value_colour,
                       font=('TkDefaultFont', 13, 'bold'), width=w - 20)
    ly = y + 48
    for line in lines:
        if ly + 14 > y + h:
            break
        canvas.create_text(x + 10, ly, anchor='nw', text=_fit(line, w - 20), fill=pal.text2, font=('TkDefaultFont', 9))
        ly += 15


def _fit(s: str, width: int) -> str:
    most = max(4, width // 6)
    return s if len(s) <= most else s[:most - 3] + '...'


def ask_text(parent, title, text, ok='Save') -> str:
    """view_common AskText: a typed answer, '' = cancelled."""
    from tkinter import simpledialog
    v = simpledialog.askstring(title, text + '\n\n(' + ok + ' = OK)', parent=parent)
    return (v or '').strip()


def tell(parent, title, text, kind='info'):
    from tkinter import messagebox
    {'info': messagebox.showinfo, 'warning': messagebox.showwarning, 'error': messagebox.showerror}[kind](
        title, text, parent=parent)


def table_text(name, cols, rows, most):
    """The --dump of one table (cockpit Dump's table())."""
    out = ['', '== %s (%d)' % (name, len(rows)), ''.join(c[0] + ' | ' for c in cols)]
    for r in rows[:most]:
        out.append(''.join(f + ' | ' for f in r))
    return out
