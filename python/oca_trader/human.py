# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Human controls (owner 11/20: "from some of the windows the view is allowed to make trading changes"; OSA's human
controls carried over): what a person tells the CIP trader while watching it, from the OCA windows (cockpit, trader
flow, trades). The trader reads them every cycle.

  <mode dir>/human/controls.json       standing controls for one ET day (ignored on other days)
    {"day": "2026-11-20", "pause_entries": {"all": false, "reason": "..."},
     "coins": {"PEPE-USD": {"block": true, "size_factor": 0.5, "reason": "..."}}}
  <mode dir>/human/commands/<id>.json  one-shot commands, each done once
    {"id": "h...", "time": "2026-11-20T15:00:00", "coin": "PEPE-USD" | "*", "action": "...", "reason": "...",
     "order": "<client order id>", "price": 1.23}

  pause_entries   no new entries; working buys, held coins and exits are left alone
  block           the coin gets no new entry today ("human: blocked ...")
  size_factor     new entries in the coin sized smaller: 0.1 to 1 (never larger: the hard limits stay)
  cancel_buys     cancel the coin's working entry buys now ("*": every coin's)
  sell_now        cancel the coin's orders and sell what the trader holds at market
  cancel_order    cancel one working entry buy ("order": its client order id)
  raise_stop      raise a held coin's stop ("price": over the current stop, under the last price; never lower):
                  the bracket exits are placed again at the new stop

Nothing here buys, raises a size or loosens a limit. Every change and every command is a ledger line
('human_controls', 'human'). An unreadable controls file keeps the day's last good controls. A command older than COMMAND_MAX_AGE_MIN minutes or from another day is never done
(recorded as expired). oca_prod's C++ trader (cpp/oca_trader/human.h) reads the same files the same way.
"""

from __future__ import annotations

import datetime
import json
import re
from pathlib import Path

ACTIONS = ('cancel_buys', 'sell_now', 'cancel_order', 'raise_stop')
COMMAND_MAX_AGE_MIN = 15
SIZE_RANGE = (0.1, 1.0)


def human_dir(mode_dir) -> Path:
    return Path(mode_dir) / 'human'


def _f(v):
    try:
        x = float(v)
    except (TypeError, ValueError):
        return None
    return x if x == x else None


def load_controls(mode_dir, day: str):
    """Today's controls, cleaned: {'pause': reason or None, 'coins': {coin: {'block': reason or None,
    'size_factor': f}}}. A missing or other-day file is no controls; an unreadable (torn) one is None: the trader
    keeps the last good controls of the day (its last human_controls line), so a block or pause never lifts by
    accident."""
    out = {'pause': None, 'coins': {}}
    p = human_dir(mode_dir) / 'controls.json'
    if not p.exists():
        return out
    try:
        doc = json.loads(p.read_text())
    except (OSError, ValueError):
        return None
    if not isinstance(doc, dict):
        return None
    if str(doc.get('day', '')) != day:
        return out
    pe = doc.get('pause_entries')
    if isinstance(pe, dict) and pe.get('all') is True:
        out['pause'] = str(pe.get('reason') or 'paused')
    coins = doc.get('coins')
    if isinstance(coins, dict):
        for coin in sorted(coins):
            c = coins[coin]
            if not isinstance(c, dict):
                continue
            e = {'block': None, 'size_factor': 1.0}
            if c.get('block') is True:
                e['block'] = str(c.get('reason') or 'blocked')
            f = _f(c.get('size_factor'))
            if f is not None:
                e['size_factor'] = min(SIZE_RANGE[1], max(SIZE_RANGE[0], f))
            if e['block'] or e['size_factor'] != 1.0:
                out['coins'][str(coin)] = e
    return out


def commands(mode_dir) -> list:
    """The command files, by name: [(id, doc or None)]."""
    d = human_dir(mode_dir) / 'commands'
    if not d.is_dir():
        return []
    out = []
    for p in sorted(d.iterdir()):
        if not re.fullmatch(r'h[0-9a-z]{4,40}\.json', p.name):
            continue
        try:
            doc = json.loads(p.read_text())
        except (OSError, ValueError):
            doc = None
        out.append((p.stem, doc if isinstance(doc, dict) else None))
    return out


def command_problem(doc, now: datetime.datetime) -> str:
    """Why a command is not done ('' = do it)."""
    if doc is None:
        return 'unreadable'
    if doc.get('action') not in ACTIONS:
        return 'unknown action %r' % doc.get('action')
    try:
        t = datetime.datetime.fromisoformat(str(doc.get('time')))
    except ValueError:
        return 'no time'
    if t.date() != now.date() or (now - t).total_seconds() > COMMAND_MAX_AGE_MIN * 60 or t > now + datetime.timedelta(minutes=5):
        return 'expired'
    return ''
