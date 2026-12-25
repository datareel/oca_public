# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The trade settings catalog for the settings window: every TradeSettings field with its group, kind, default and
help text, read from settings.py itself (the group headings and the comment after each field), so the window never
drifts from the code.

    catalog()                       [Setting(key, group, kind, default, help, live_only)]
    from_text(kind, text)           a field's text -> its value (ValueError with a readable message)
    to_text(kind, value)
"""

from __future__ import annotations

import dataclasses
import re
from pathlib import Path

from .settings import RISK_KEYS, TradeSettings

FIELD = re.compile(r'^    (\w+): (\w+) = (.+?)(?:\s+#\s?(.*))?$')
HEADING = re.compile(r'^    # (.+)$')
MORE = re.compile(r'^\s{20,}# ?(.*)$')
CHOICES = {'downtrend_gate': ('record', 'block', 'off'), 'regime_gate': ('record', 'block', 'off'), 'similar_gate': ('record', 'block', 'off'), 'news_gate': ('record', 'block', 'off'),
           'chase_gate': ('record', 'block', 'off'), 'flow_gate': ('record', 'block', 'off'), 'btc_gate': ('record', 'block', 'off'),
           'unlock_gate': ('record', 'block', 'off'), 'btc_crash_cancel': ('act', 'record', 'off'), 'news_exit': ('act', 'record', 'off'), 'goal_period': ('daily', 'weekly', 'monthly', 'yearly'),
           'live_goal_period': ('daily', 'weekly', 'monthly', 'yearly'), 'live_quote': ('USD', 'USDC')}
# help for the fields without a comment in settings.py
HELP = {
    'chase_max_change_24h': 'chase_gate: a 24 hour change at or over this (0.10 = 10%) is chasing',
    'chase_volume_x': 'chase_gate: a last hour at this many times the normal volume without buyers in charge is chasing',
    'flow_min_buy_share': 'flow_gate: the share of buy prints a long needs (0.60 = 60%)',
    'flow_min_book_ratio': 'flow_gate: the 2% bid / ask book depth ratio a long needs',
    'flow_window_min': 'flow_gate / chase_gate: minutes of prints and books read',
    'btc_drop_4h_pct': 'btc_gate: no new long after BTC fell this % over its last 4 hourly bars',
    'no_long_start': 'btc_gate: no new longs from this ET time (HH:MM; empty = none)',
    'no_long_end': 'btc_gate: ... to this ET time',
    'unlock_days_before': 'unlock_gate: days before a token unlock with no new long',
    'btc_crash_pct': 'btc_crash_cancel: BTC this % under its high of the last btc_crash_min minutes',
    'btc_crash_min': 'btc_crash_cancel: minutes of closed 5 minute BTC bars read (15 or more)',
    'max_open_positions': 'coins held or being bought at the same time',
    'min_day_trade_score': 'the CIP Day_Trade_Score a coin needs to be traded',
    'max_volume_rank': 'trade only the top N coins by 24 h dollar volume',
    'max_spread_pct': 'refuse a coin whose bid/ask spread is wider than this %',
    'entry_end': 'US Eastern: the last time a new entry is placed',
    'symbol_denylist': 'coins never traded, e.g. USDT-USD, DOGE-USD',
    'short_max_positions': 'futures shorts open at the same time',
    'goal_enabled': 'AGBRF on: the goal sets the risk per trade and when the day stops',
    'live_max_position_dollars': 'live: max_position_dollars', 'live_max_risk_per_trade': 'live: max_risk_per_trade',
    'live_max_open_positions': 'live: max_open_positions', 'live_max_orders_per_day': 'live: max_orders_per_day',
    'live_max_orders_per_minute': 'live: orders sent to Coinbase in any 60 s (closes too), at most 30',
    'live_min_day_trade_score': 'live: min_day_trade_score', 'live_goal_period': 'live: goal_period',
    'live_goal_amount': 'live: goal_amount', 'live_goal_base_capital': 'live: goal_base_capital',
}
TIME_KEYS = ('entry_start', 'entry_end', 'manage_end', 'flatten_at')


@dataclasses.dataclass
class Setting:
    key: str
    group: str
    kind: str          # float, int, bool, str, time, choice, symbols
    default: object
    help: str
    risk: bool         # live mode takes the code default, not the file (RISK_KEYS)
    live_only: bool    # a live_* limit: production (oca_prod) only, unused in DEV


def catalog() -> list:
    src = Path(__file__).with_name('settings.py').read_text().splitlines()
    start = next(i for i, l in enumerate(src) if l.startswith('class TradeSettings'))
    defaults = TradeSettings()
    out, group, last, in_heading = [], 'Trader limits', None, False
    for line in src[start + 1:]:
        if line.startswith('    def ') or line.startswith('    @'):
            break
        m = FIELD.match(line)
        if m:
            key, typ = m.group(1), m.group(2)
            kind = {'float': 'float', 'int': 'int', 'bool': 'bool', 'list': 'symbols'}.get(typ, 'str')
            if key in CHOICES:
                kind = 'choice'
            elif key in TIME_KEYS:
                kind = 'time'
            last = Setting(key, group, kind, getattr(defaults, key), (m.group(4) or HELP.get(key, '')).strip(), key in RISK_KEYS,
                           key.startswith('live_'))
            out.append(last)
            in_heading = False
            continue
        m = MORE.match(line)
        if m and last is not None:
            last.help = (last.help + ' ' + m.group(1).strip()).strip()
            continue
        m = HEADING.match(line)
        if m:
            if not in_heading:                  # the first line of a comment block names the group
                text = m.group(1).strip()
                group = re.split(r'[(:]', text)[0].strip().rstrip('.') or group
            in_heading, last = True, None
            continue
        in_heading = False
    return out


def to_text(kind: str, value) -> str:
    if value is None:
        return ''
    if kind == 'symbols':
        return ', '.join(value)
    if kind == 'bool':
        return 'true' if value else 'false'
    if kind == 'float':
        return '%g' % value
    return str(value)


def from_text(kind: str, text: str, key: str = ''):
    text = text.strip()
    if kind == 'float':
        try:
            return float(text)
        except ValueError:
            raise ValueError('a number, like 2.5') from None
    if kind == 'int':
        try:
            return int(text)
        except ValueError:
            raise ValueError('a whole number') from None
    if kind == 'bool':
        if text.lower() in ('true', 'yes', '1', 'on'):
            return True
        if text.lower() in ('false', 'no', '0', 'off'):
            return False
        raise ValueError('true or false')
    if kind == 'time':
        if not re.fullmatch(r'([01]\d|2[0-3]):[0-5]\d', text):
            raise ValueError('a US Eastern time HH:MM, like 22:00')
        return text
    if kind == 'choice':
        if text not in CHOICES.get(key, ()):
            raise ValueError('one of ' + ', '.join(CHOICES.get(key, ())))
        return text
    if kind == 'symbols':
        return [s.strip().upper() for s in text.replace(';', ',').split(',') if s.strip()]
    return text
