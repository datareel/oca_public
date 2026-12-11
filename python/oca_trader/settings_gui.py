# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA settings window (Tk): view and change every trade setting (trade_settings.json), like OSA's settings GUI.

    automate/oca_settings_gui.sh [--core dev]        (python3 -m oca_trader.settings_gui)

Tabs:
  Trader          the settings by group (from settings_catalog: the code's own help text and defaults); a changed
                  value is yellow, a bad one red; the impact panel says what the edited settings do next to the
                  saved ones
  Models          etc/oca_cip.json, oca_tam.json, oca_fam.json (oca_common/settings_files.py): read every run
  Managers        the process managers' files (schedules, cadences, timeouts): each manager reloads its file
  Change history  every saved change of every file with its note, old and new values; restore an earlier version
Saving goes through settings_store / settings_files: the checks, a note, a backup of the old file and a change record.
Nothing is written until Save. downtrend_gate 'block' asks for a typed confirmation (it waits for the owner's OK).
"""

from __future__ import annotations

import json
import tkinter as tk
from tkinter import messagebox, simpledialog, ttk

from oca_common import settings_files as sfiles

from . import settings_catalog as catalog
from . import settings_store as store

CHANGED_BG = '#fff4ce'
ERROR_BG = '#ffd6d6'
NORMAL_BG = 'white'


class Model:
    """The window's state without Tk: saved values, edits, problems (the tests drive this)."""

    def __init__(self, st: store.Store):
        self.st = st
        self.settings = catalog.catalog()
        self.by_key = {s.key: s for s in self.settings}
        self.reload()

    def reload(self):
        self.loaded = self.st.read()
        self.saved = self.st.effective(self.loaded.overrides)
        self.edits, self.bad = {}, {}

    def groups(self):
        out = []
        for s in self.settings:
            if s.group not in out:
                out.append(s.group)
        return out

    def value(self, key):
        return self.edits.get(key, self.saved[key])

    def set_text(self, key, text) -> str:
        """'' when the text is a good value (kept as an edit), else the problem."""
        s = self.by_key[key]
        try:
            v = catalog.from_text(s.kind, text, key)
        except ValueError as error:
            self.bad[key] = str(error)
            return str(error)
        self.bad.pop(key, None)
        if v == self.saved[key]:
            self.edits.pop(key, None)
        else:
            self.edits[key] = v
        return ''

    def values(self):
        out = dict(self.saved)
        out.update(self.edits)
        return out

    def problems(self, confirm_block=False):
        if self.bad:
            return ['%s: %s' % kv for kv in sorted(self.bad.items())]
        return self.st.check(self.st.compact(self.values()), confirm_block)

    def save(self, note, confirm_block=False, actor=None):
        rec = self.st.save(self.values(), self.loaded, note, actor=actor, confirm_block=confirm_block)
        self.reload()
        return rec


def file_to_text(kind, value) -> str:
    if kind == 'json':
        return json.dumps(value)
    if kind == 'list':
        return ', '.join(value)
    return catalog.to_text({'time': 'time'}.get(kind, kind), value)


def file_from_text(kind, text, key=''):
    text = text.strip()
    if kind == 'json':
        try:
            return json.loads(text)
        except ValueError:
            raise ValueError('JSON, like [{"at": "00:40", "jobs": ["validate"]}]') from None
    if kind == 'list':
        return [x.strip() for x in text.replace(';', ',').split(',') if x.strip()]
    if kind == 'choice':
        if text not in sfiles.CHOICES.get(key, ()):
            raise ValueError('one of ' + ', '.join(sfiles.CHOICES.get(key, ())))
        return text
    return catalog.from_text(kind, text, key)


class FileModel:
    """One settings file's state without Tk (a model or manager file; the tests drive this)."""

    def __init__(self, st: sfiles.FileStore):
        self.st = st
        self.settings = st.spec.settings
        self.by_key = {s.key: s for s in self.settings}
        self.reload()

    def reload(self):
        self.loaded = self.st.read()
        self.saved = self.st.effective(self.loaded.overrides)
        self.edits, self.bad = {}, {}

    def value(self, key):
        return self.edits.get(key, self.saved[key])

    def set_text(self, key, text) -> str:
        try:
            v = file_from_text(self.by_key[key].kind, text, key)
        except ValueError as error:
            self.bad[key] = str(error)
            return str(error)
        self.bad.pop(key, None)
        if v == self.saved[key]:
            self.edits.pop(key, None)
        else:
            self.edits[key] = v
        return ''

    def values(self):
        out = dict(self.saved)
        out.update(self.edits)
        return out

    def problems(self):
        if self.bad:
            return ['%s: %s' % kv for kv in sorted(self.bad.items())]
        return self.st.check(self.st.compact(self.values()))

    def save(self, note, actor=None):
        rec = self.st.save(self.values(), self.loaded, note, actor=actor)
        self.reload()
        return rec


class FileTab(ttk.Frame):
    """A tab of several settings files (one shown at a time): the form, the impact panel, Save / Reload / Undo."""

    def __init__(self, parent, app, specs, label, after_save):
        super().__init__(parent)
        self.app, self.after_save = app, after_save
        self.models = {sp.title: FileModel(sfiles.FileStore.default(sp)) for sp in specs}
        top = ttk.Frame(self)
        top.pack(fill='x', padx=8, pady=6)
        ttk.Label(top, text=label).pack(side='left')
        self.pick = tk.StringVar(value=specs[0].title)
        box = ttk.Combobox(top, textvariable=self.pick, values=[sp.title for sp in specs], state='readonly', width=40)
        box.pack(side='left', padx=6)
        box.bind('<<ComboboxSelected>>', lambda e: self.show())
        for text, cmd in (('Save...', self.save), ('Reload', self.reload), ('Undo edits', self.undo)):
            ttk.Button(top, text=text, command=cmd).pack(side='right', padx=3)
        self.status = ttk.Label(top, text='')
        self.status.pack(side='right', padx=10)
        self.path = ttk.Label(self, text='', foreground='#555')
        self.path.pack(anchor='w', padx=8)
        pane = ttk.PanedWindow(self, orient='horizontal')
        pane.pack(fill='both', expand=True, padx=8, pady=4)
        left = ttk.Frame(pane)
        canvas = tk.Canvas(left, highlightthickness=0)
        sb = ttk.Scrollbar(left, orient='vertical', command=canvas.yview)
        self.form = ttk.Frame(canvas)
        self.form.bind('<Configure>', lambda e: canvas.configure(scrollregion=canvas.bbox('all')))
        canvas.create_window((0, 0), window=self.form, anchor='nw')
        canvas.configure(yscrollcommand=sb.set)
        canvas.pack(side='left', fill='both', expand=True)
        sb.pack(side='right', fill='y')
        right = ttk.Frame(pane)
        ttk.Label(right, text='What these settings do (edited / saved)').pack(anchor='w')
        self.impact = tk.Text(right, wrap='word', height=30, width=48)
        self.impact.pack(fill='both', expand=True)
        pane.add(left, weight=3)
        pane.add(right, weight=2)
        self.entries = {}
        self.show()

    @property
    def model(self) -> FileModel:
        return self.models[self.pick.get()]

    def show(self):
        for w in self.form.winfo_children():
            w.destroy()
        self.entries = {}
        m = self.model
        self.path.configure(text='%s  (%s)' % (m.st.path, 'saved file' if m.loaded.text is not None
                                               else 'no file yet: the defaults'))
        row, group = 0, None
        for s in m.settings:
            if s.group != group and m.st.spec.kind == 'model':
                group = s.group
                ttk.Label(self.form, text=group, font=('TkDefaultFont', 11, 'bold')).grid(
                    row=row, column=0, sticky='w', padx=4, pady=(12, 0))
                row += 1
            ttk.Label(self.form, text=s.key, font=('TkDefaultFont', 10, 'bold')).grid(row=row, column=0, sticky='w',
                                                                                    padx=4, pady=(8, 0))
            if s.kind in ('choice', 'bool'):
                vals = sfiles.CHOICES.get(s.key, ('true', 'false'))
                w = ttk.Combobox(self.form, values=vals, state='readonly', width=30)
                w.set(file_to_text(s.kind, m.value(s.key)))
                w.bind('<<ComboboxSelected>>', lambda e, k=s.key: self.edited(k))
            else:
                w = tk.Entry(self.form, width=70 if s.kind == 'json' else 34)
                w.insert(0, file_to_text(s.kind, m.value(s.key)))
                w.bind('<KeyRelease>', lambda e, k=s.key: self.edited(k))
            self.entries[s.key] = w
            w.grid(row=row, column=1, sticky='w', padx=4, pady=(8, 0))
            row += 1
            ttk.Label(self.form, text='%s  [default %s]' % (s.help or '', file_to_text(s.kind, s.default)),
                      wraplength=640, foreground='#555').grid(row=row, column=0, columnspan=2, sticky='w', padx=12)
            row += 1
            self.color(s.key)
        self.refresh()

    def edited(self, key):
        self.model.set_text(key, self.entries[key].get())
        self.color(key)
        self.refresh()

    def color(self, key):
        w = self.entries.get(key)
        if isinstance(w, tk.Entry) and not isinstance(w, ttk.Combobox):
            w.configure(bg=ERROR_BG if key in self.model.bad else CHANGED_BG if key in self.model.edits
                        else NORMAL_BG)

    def refresh(self):
        m = self.model
        n = len(m.edits)
        probs = m.problems()
        self.status.configure(text='%d unsaved change%s%s' % (n, '' if n == 1 else 's',
                                                              ('; ' + probs[0]) if probs else ''))
        new, old = sfiles.impact(m.st.spec, m.values()), sfiles.impact(m.st.spec, m.saved)
        self.impact.delete('1.0', 'end')
        for a, b in zip(new, old):
            self.impact.insert('end', a + '\n' + ('' if a == b else '   saved: ' + b + '\n') + '\n')

    def undo(self):
        self.model.edits, self.model.bad = {}, {}
        self.show()

    def reload(self):
        if self.unsaved() and not messagebox.askyesno('Reload', 'Drop the unsaved changes?'):
            return
        for m in self.models.values():
            m.reload()
        self.show()

    def unsaved(self) -> int:
        return sum(len(m.edits) for m in self.models.values())

    def save(self):
        m = self.model
        probs = m.problems()
        if probs:
            messagebox.showerror('Not saved', '\n'.join(probs))
            return
        changes = '\n'.join('%s: %s -> %s' % (k, m.saved[k], v) for k, v in sorted(m.edits.items()))
        note = simpledialog.askstring('Save', 'Why? (a note for the change history)\n\n' + changes, parent=self)
        if not note:
            return
        try:
            m.save(note)
        except sfiles.SaveError as error:
            messagebox.showerror('Not saved', str(error))
            return
        self.show()
        self.after_save()
        messagebox.showinfo('Saved', 'Saved. %s' % ('The next run reads it.' if m.st.spec.kind == 'model'
                                                    else 'The manager reloads it within a few seconds.'))


class App(tk.Tk):
    def __init__(self, st: store.Store):
        super().__init__(className='oca_settings_tk')     # its WM_CLASS: the GNOME entry (oca_desktop_files.sh)
        try:
            from oca_monitor.common import set_icon, add_help_menu
            set_icon(self)
            add_help_menu(self)
        except Exception:      # the window works without its icon
            pass
        self.model = Model(st)
        self.title('OCA settings: %s' % st.path)
        self.geometry('1100x760')
        self.entries = {}
        nb = ttk.Notebook(self)
        nb.pack(fill='both', expand=True)
        self.trader = ttk.Frame(nb)
        self.hist = ttk.Frame(nb)
        nb.add(self.trader, text='Trader')
        specs = sfiles.files()
        self.models_tab = FileTab(nb, self, [sp for sp in specs if sp.kind == 'model'], 'Model', self._fill_history)
        self.managers_tab = FileTab(nb, self, [sp for sp in specs if sp.kind == 'manager'], 'Manager',
                                    self._fill_history)
        nb.add(self.models_tab, text='Models')
        nb.add(self.managers_tab, text='Managers')
        nb.add(self.hist, text='Change history')
        self._build_trader()
        self._build_history()
        self.protocol('WM_DELETE_WINDOW', self.close)

    # ---- trader tab ----
    def _build_trader(self):
        top = ttk.Frame(self.trader)
        top.pack(fill='x', padx=8, pady=6)
        ttk.Label(top, text='Groups').pack(side='left')
        self.group = tk.StringVar(value=self.model.groups()[0])
        box = ttk.Combobox(top, textvariable=self.group, values=self.model.groups(), state='readonly', width=48)
        box.pack(side='left', padx=6)
        box.bind('<<ComboboxSelected>>', lambda e: self._show_group())
        for text, cmd in (('Save...', self.save), ('Reload', self.reload), ('Undo edits', self.undo)):
            ttk.Button(top, text=text, command=cmd).pack(side='right', padx=3)
        self.status = ttk.Label(top, text='')
        self.status.pack(side='right', padx=10)
        pane = ttk.PanedWindow(self.trader, orient='horizontal')
        pane.pack(fill='both', expand=True, padx=8, pady=4)
        left = ttk.Frame(pane)
        canvas = tk.Canvas(left, highlightthickness=0)
        sb = ttk.Scrollbar(left, orient='vertical', command=canvas.yview)
        self.form = ttk.Frame(canvas)
        self.form.bind('<Configure>', lambda e: canvas.configure(scrollregion=canvas.bbox('all')))
        canvas.create_window((0, 0), window=self.form, anchor='nw')
        canvas.configure(yscrollcommand=sb.set)
        canvas.pack(side='left', fill='both', expand=True)
        sb.pack(side='right', fill='y')
        right = ttk.Frame(pane)
        ttk.Label(right, text='What these settings do (edited / saved)').pack(anchor='w')
        self.impact = tk.Text(right, wrap='word', height=30, width=48)
        self.impact.pack(fill='both', expand=True)
        pane.add(left, weight=3)
        pane.add(right, weight=2)
        self._show_group()

    def _show_group(self):
        for w in self.form.winfo_children():
            w.destroy()
        self.entries = {}
        row = 0
        for s in self.model.settings:
            if s.group != self.group.get():
                continue
            name = s.key + ('  (live, production only)' if s.live_only else '')
            ttk.Label(self.form, text=name, font=('TkDefaultFont', 10, 'bold')).grid(row=row, column=0, sticky='w',
                                                                                  padx=4, pady=(8, 0))
            if s.kind in ('choice', 'bool'):
                vals = catalog.CHOICES.get(s.key, ('true', 'false'))
                w = ttk.Combobox(self.form, values=vals, state='readonly', width=30)
                w.set(catalog.to_text(s.kind, self.model.value(s.key)))
                w.bind('<<ComboboxSelected>>', lambda e, k=s.key: self._edited(k))
                self.entries[s.key] = w
            else:
                w = tk.Entry(self.form, width=34)
                w.insert(0, catalog.to_text(s.kind, self.model.value(s.key)))
                w.bind('<KeyRelease>', lambda e, k=s.key: self._edited(k))
                self.entries[s.key] = w
            w.grid(row=row, column=1, sticky='w', padx=4, pady=(8, 0))
            row += 1
            ttk.Label(self.form, text='%s  [default %s]' % (s.help or '', catalog.to_text(s.kind, s.default)),
                      wraplength=560, foreground='#555').grid(row=row, column=0, columnspan=2, sticky='w', padx=12)
            row += 1
            self._color(s.key)
        self._refresh()

    def _edited(self, key):
        self.model.set_text(key, self.entries[key].get())
        self._color(key)
        self._refresh()

    def _color(self, key):
        w = self.entries.get(key)
        if isinstance(w, tk.Entry) and not isinstance(w, ttk.Combobox):
            w.configure(bg=ERROR_BG if key in self.model.bad else CHANGED_BG if key in self.model.edits
                        else NORMAL_BG)

    def _refresh(self):
        n = len(self.model.edits)
        probs = self.model.problems(confirm_block=True)
        self.status.configure(text='%d unsaved change%s%s' % (n, '' if n == 1 else 's',
                                                              ('; ' + probs[0]) if probs else ''))
        new, old = store.impact(self.model.values()), store.impact(self.model.saved)
        self.impact.delete('1.0', 'end')
        for a, b in zip(new, old):
            self.impact.insert('end', a + '\n' + ('' if a == b else '   saved: ' + b + '\n') + '\n')

    def undo(self):
        self.model.edits, self.model.bad = {}, {}
        self._show_group()

    def reload(self):
        if self.model.edits and not messagebox.askyesno('Reload', 'Drop the unsaved changes?'):
            return
        self.model.reload()
        self._show_group()
        self._fill_history()

    def save(self):
        confirm = False
        if self.model.value('downtrend_gate') == 'block' and self.model.saved['downtrend_gate'] != 'block':
            typed = simpledialog.askstring('Block buys in a downtrend',
                                           "This makes the downtrend gate REFUSE entries. The owner's rule: only with "
                                           "the owner's OK. Type BLOCK to go ahead.", parent=self)
            if typed != 'BLOCK':
                return
            confirm = True
        probs = self.model.problems(confirm_block=confirm or self.model.saved['downtrend_gate'] == 'block')
        if probs:
            messagebox.showerror('Not saved', '\n'.join(probs))
            return
        changes = '\n'.join('%s: %s -> %s' % (k, self.model.saved[k], v) for k, v in sorted(self.model.edits.items()))
        note = simpledialog.askstring('Save', 'Why? (a note for the change history)\n\n' + changes, parent=self)
        if not note:
            return
        try:
            self.model.save(note, confirm_block=confirm or self.model.saved['downtrend_gate'] == 'block')
        except store.SaveError as error:
            messagebox.showerror('Not saved', str(error))
            return
        self._show_group()
        self._fill_history()
        messagebox.showinfo('Saved', 'Saved. The trader reads it on its next cycle.')

    # ---- history tab ----
    def _build_history(self):
        cols = ('time', 'file', 'actor', 'note', 'changes')
        self.tree = ttk.Treeview(self.hist, columns=cols, show='headings', height=14)
        for c, w in zip(cols, (170, 190, 90, 280, 440)):
            self.tree.heading(c, text=c)
            self.tree.column(c, width=w, anchor='w')
        self.tree.pack(fill='x', padx=8, pady=6)
        self.tree.bind('<<TreeviewSelect>>', lambda e: self._detail())
        ttk.Button(self.hist, text='Restore the settings from before this change...',
                   command=self.restore).pack(anchor='w', padx=8)
        self.detail = tk.Text(self.hist, wrap='word')
        self.detail.pack(fill='both', expand=True, padx=8, pady=6)
        self._fill_history()

    def _fill_history(self):
        self.records = list(reversed(sfiles.history(self.model.st.root)))
        self.tree.delete(*self.tree.get_children())
        for i, r in enumerate(self.records):
            self.tree.insert('', 'end', iid=str(i), values=(
                r['time'], r.get('file', 'trade_settings.json'), r.get('actor', ''), r.get('note', ''),
                ', '.join('%s %s->%s' % (c['key'], c['old'], c['new']) for c in r['changes'])))

    def _selected(self):
        sel = self.tree.selection()
        return self.records[int(sel[0])] if sel else None

    def _detail(self):
        r = self._selected()
        self.detail.delete('1.0', 'end')
        if r:
            self.detail.insert('end', json.dumps(r, indent=2, default=str))

    def restore(self):
        r = self._selected()
        if not r:
            return
        note = simpledialog.askstring('Restore', 'Why? (restores the settings from before %s)' % r['time'],
                                      parent=self)
        if not note:
            return
        f = r.get('file', 'trade_settings.json')
        try:
            if f == 'trade_settings.json':
                self.model.st.restore(r, note, confirm_block=(r.get('before') or {}).get('downtrend_gate') == 'block')
            else:
                tab = next((t for t in (self.models_tab, self.managers_tab) for m in t.models.values()
                            if m.st.spec.file == f), None)
                fm = next((m for m in tab.models.values() if m.st.spec.file == f), None) if tab else None
                if fm is None:
                    messagebox.showerror('Not restored', '%s is not a file this window edits' % f)
                    return
                fm.st.restore(r, note)
                fm.reload()
                tab.show()
        except (store.SaveError, sfiles.SaveError) as error:
            messagebox.showerror('Not restored', str(error))
            return
        self.model.reload()
        self._show_group()
        self._fill_history()

    def close(self):
        n = len(self.model.edits) + self.models_tab.unsaved() + self.managers_tab.unsaved()
        if n and not messagebox.askyesno('Quit', 'Quit without saving %d changes?' % n):
            return
        self.destroy()


def main(argv=None) -> int:
    st = store.Store.default()
    App(st).mainloop()
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
