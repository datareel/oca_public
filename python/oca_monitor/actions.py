# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The trading changes the OCA Tk windows can make (oca_prod cpp/ocamon/trader_actions.h carried over). Every one
writes a file the trader reads on its next cycle (oca_trader/human.py, manual.py) after a confirmation, and is
recorded in <root>/db/monitor/human_actions.jsonl:

  a coin    Block today / Unblock, Size factor..., Cancel its buys, Sell now, Raise the stop..., Trade by hand
  an order  Cancel this buy
  the day   Pause entries / Resume, Cancel every buy
Nothing here buys, raises a size or loosens a limit (a manual ticket is the person's own, in its window).
DEV (oca_public) trades virtual only: a target that is not a virtual mode is refused before any file is written.
"""

from __future__ import annotations

import json
import os
import random
import subprocess
import sys
import time

from .common import dump, et_day, et_now_text, et_of, price, read_json

DEV_MODES = ('virtual', 'virtual_futures', 'virtual_tam', 'virtual_fam')


class Target:
    def __init__(self, root, mode, label):
        self.root, self.mode, self.label = root, mode, label

    def mode_dir(self):
        return self.root + '/trading/coinbase/' + self.mode


def allowed(t: Target) -> str:
    """'' when oca_public may change this trader, else why not (DEV is virtual only)."""
    if not t.mode.startswith('virtual'):
        return 'oca_public changes virtual traders only (%s is %s): use oca_prod\'s windows' % (t.label, t.mode)
    return ''


def write_atomic(path, text) -> bool:
    try:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        tmp = path + '.tmp'
        with open(tmp, 'w', encoding='utf-8') as f:
            f.write(text)
        os.replace(tmp, path)
        return True
    except OSError:
        return False


def record(t: Target, what: dict):
    r = dict(what)
    r['time'] = et_now_text()
    r['root'] = t.root
    r['mode'] = t.mode
    r['actor'] = os.environ.get('USER', '')
    os.makedirs(t.root + '/db/monitor', exist_ok=True)
    with open(t.root + '/db/monitor/human_actions.jsonl', 'a', encoding='utf-8') as f:
        f.write(dump(r) + '\n')


def load_controls(t: Target) -> dict:
    d = read_json(t.mode_dir() + '/human/controls.json')
    today = et_day(int(time.time()))
    if not isinstance(d, dict) or d.get('day', '') != today:
        d = {'day': today, 'pause_entries': {'all': False, 'reason': ''}, 'coins': {}}
    if not isinstance(d.get('coins'), dict):
        d['coins'] = {}
    return d


def save_controls(t: Target, d: dict) -> bool:
    return write_atomic(t.mode_dir() + '/human/controls.json', json.dumps(d, sort_keys=True, indent=1) + '\n')


def write_command(t: Target, cmd: dict) -> bool:
    et = et_of(int(time.time()))
    cid = 'h%02d%02d%02d%02d%02d%02d%04x' % (et.year % 100, et.month, et.day, et.hour, et.minute, et.second,
                                            random.getrandbits(16))
    cmd = dict(cmd, id=cid, time=et_now_text())
    return write_atomic(t.mode_dir() + '/human/commands/' + cid + '.json', json.dumps(cmd, sort_keys=True, indent=1) + '\n')


def controls_line(t: Target) -> str:
    c = read_json(t.mode_dir() + '/human/controls.json')
    if not isinstance(c, dict) or c.get('day', '') != et_day(int(time.time())):
        return ''
    s = ''
    pe = c.get('pause_entries')
    if isinstance(pe, dict) and pe.get('all', False):
        s += 'ENTRIES PAUSED (' + str(pe.get('reason', '')) + ')'
    coins = c.get('coins')
    if isinstance(coins, dict):
        for k in sorted(coins):
            v = coins[k] if isinstance(coins[k], dict) else {}
            e = ''
            if v.get('block', False):
                e += 'blocked'
            f = v.get('size_factor', 1.0)
            if isinstance(f, (int, float)) and f < 1.0:
                e += (', ' if e else '') + 'size %g' % f
            if e:
                s += ('; ' if s else '') + k + ' ' + e
    return 'Human controls: ' + s if s else ''


# ---- Tk menus ----

def _confirm(parent, t, title, what):
    from .common import ask_text
    head = 'LIVE (real money). ' if t.mode == 'live' else 'Live preview. ' if t.mode == 'live_preview' else ''
    return ask_text(parent, title, head + what + '\n\nThe trader (' + t.label + ', ' + t.mode +
                    ') does it on its next cycle. Why? (recorded in its ledger)', 'Do it')


def open_manual_trade(t: Target, coin: str, side: str):
    here = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    subprocess.Popen([sys.executable, '-m', 'oca_monitor.manual_trade_app', '--data=' + t.root, '--mode=' + t.mode,
                      '--coin=' + coin, '--side=' + side], cwd=here, start_new_session=True)


def _popup(parent, event, items):
    import tkinter as tk
    m = tk.Menu(parent, tearoff=0)
    for it in items:
        if it is None:
            m.add_separator()
        else:
            m.add_command(label=it[0], command=it[1])
    try:
        m.tk_popup(event.x_root, event.y_root)
    finally:
        m.grab_release()


def coin_menu(parent, event, t: Target, coin: str, held: bool, order: str = '', after=None):
    from .common import ask_text, tell
    c = load_controls(t)
    cc = c['coins'].get(coin, {}) if isinstance(c['coins'].get(coin), dict) else {}
    blocked = bool(cc.get('block', False))

    def done(ok, rec, reason):
        rec['reason'] = reason
        if not ok:
            tell(parent, 'Not written', "Could not write the trader's file.", 'error')
            return
        record(t, rec)
        if after:
            after()

    def guard():
        why = allowed(t)
        if why:
            tell(parent, 'Not allowed here', why, 'warning')
        return not why

    def block():
        if not guard():
            return
        reason = _confirm(parent, t, ('Unblock ' if blocked else 'Block ') + coin,
                          'Allow new entries in ' + coin + ' again today.' if blocked else
                          'No new entries in ' + coin + ' for the rest of today (held coins and exits stay).')
        if not reason:
            return
        e = c['coins'].setdefault(coin, {})
        e['block'] = not blocked
        e['reason'] = reason
        done(save_controls(t, c), {'coin': coin, 'action': 'unblock' if blocked else 'block'}, reason)

    def size():
        if not guard():
            return
        v = ask_text(parent, 'Size factor ' + coin,
                     'New entries in this coin at this fraction of their size today: 0.1 to 1 (never larger).', 'Next')
        if not v:
            return
        try:
            f = float(v)
        except ValueError:
            f = 0.0
        if not (0.1 <= f <= 1.0):
            tell(parent, 'Size factor', 'A number from 0.1 to 1.', 'error')
            return
        reason = _confirm(parent, t, 'Size factor ' + coin, 'New entries in %s at %g of their size today.' % (coin, f))
        if not reason:
            return
        e = c['coins'].setdefault(coin, {})
        e['size_factor'] = f
        e['reason'] = reason
        done(save_controls(t, c), {'coin': coin, 'action': 'size_factor', 'size_factor': f}, reason)

    def cancel(one):
        if not guard():
            return
        reason = _confirm(parent, t, 'Cancel buys', 'Cancel the working buy ' + order + '.' if one else
                          'Cancel every working entry buy in ' + coin + '.')
        if not reason:
            return
        cmd = {'coin': coin, 'action': 'cancel_order' if one else 'cancel_buys', 'reason': reason}
        if one:
            cmd['order'] = order
        done(write_command(t, cmd), {'coin': coin, 'action': cmd['action']}, reason)

    def sell():
        if not guard():
            return
        reason = _confirm(parent, t, 'Sell ' + coin + ' now', 'Cancel the trader\'s orders in ' + coin +
                          ' and sell everything the trader holds in it at market.')
        if not reason:
            return
        done(write_command(t, {'coin': coin, 'action': 'sell_now', 'reason': reason}),
             {'coin': coin, 'action': 'sell_now'}, reason)

    def stop():
        if not guard():
            return
        v = ask_text(parent, 'Raise the stop ' + coin,
                     'The new stop: over the current stop and under the last price (never lower).', 'Next')
        if not v:
            return
        try:
            p = float(v)
        except ValueError:
            p = 0.0
        if not p > 0:
            tell(parent, 'Raise the stop', 'A price above 0.', 'error')
            return
        reason = _confirm(parent, t, 'Raise the stop ' + coin, 'The stop of ' + coin + ' to ' + price(p) +
                          '; the exits are placed again at it.')
        if not reason:
            return
        done(write_command(t, {'coin': coin, 'action': 'raise_stop', 'price': p, 'reason': reason}),
             {'coin': coin, 'action': 'raise_stop', 'price': p}, reason)

    items = [('Unblock (allow new entries today)' if blocked else 'Block today (no new entries)', block),
             ('Size factor... (now %g)' % cc.get('size_factor', 1.0), size), None]
    if order:
        items.append(('Cancel this buy', lambda: cancel(True)))
    items.append(('Cancel its working buys', lambda: cancel(False)))
    if held:
        items += [('Raise the stop...', stop), ('Sell now (market)', sell)]
    items += [None, ('Buy by hand (manual ticket)...', lambda: open_manual_trade(t, coin, 'buy')),
              ('Sell by hand (manual ticket, manual coins only)...', lambda: open_manual_trade(t, coin, 'sell'))]
    _popup(parent, event, items)


def day_menu(parent, event, t: Target, after=None):
    from .common import tell
    c = load_controls(t)
    paused = bool(c.get('pause_entries', {}).get('all', False))

    def pause():
        why = allowed(t)
        if why:
            tell(parent, 'Not allowed here', why, 'warning')
            return
        reason = _confirm(parent, t, 'Resume entries' if paused else 'Pause entries',
                          'New entries go ahead again.' if paused else
                          'No new entries for the rest of today; held coins, exits and working buys stay.')
        if not reason:
            return
        c['pause_entries'] = {'all': not paused, 'reason': reason}
        ok = save_controls(t, c)
        _done(parent, t, ok, {'action': 'resume' if paused else 'pause', 'reason': reason}, after)

    def cancel_all():
        why = allowed(t)
        if why:
            tell(parent, 'Not allowed here', why, 'warning')
            return
        reason = _confirm(parent, t, 'Cancel every buy', 'Cancel every working entry buy of the trader.')
        if not reason:
            return
        ok = write_command(t, {'coin': '*', 'action': 'cancel_buys', 'reason': reason})
        _done(parent, t, ok, {'action': 'cancel_buys', 'coin': '*', 'reason': reason}, after)

    _popup(parent, event, [('Resume entries' if paused else 'Pause entries (no new buys today)', pause),
                           ('Cancel every working buy', cancel_all), None,
                           ('Trade by hand (manual ticket)...', lambda: open_manual_trade(t, '', 'buy'))])


def _done(parent, t, ok, rec, after):
    from .common import tell
    if not ok:
        tell(parent, 'Not written', "Could not write the trader's file.", 'error')
        return
    record(t, rec)
    if after:
        after()
