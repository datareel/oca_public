# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Load, check, save and restore trade_settings.json for the settings window (settings_gui.py), recording every change
(OSA's osa_sip settings_store carried over). No Tk code here, so the tests drive it directly.

The file holds overrides only, like the trader reads it: a key equal to its code default is left out. Every save,
under a lock:
  1. refuses when the file changed on disk since it was loaded (someone else saved: reload first)
  2. refuses when the new settings fail the trader's own checks (TradeSettings.load) or the window's checks
     (times in order, positive limits, downtrend_gate 'block' needs a typed confirmation: the owner's OK)
  3. copies the current file to <store>/backups/trade_settings.<stamp>.json
  4. writes the new file atomically (temp file + rename)
  5. appends a record to <store>/changes.jsonl: who, when, a note, each key's old and new value and the full
     overrides before and after, so any earlier version can be restored
The store is $OCA_DATA/db/settings (the core's own root for a DEV core).

    python3 -m oca_trader.settings_store check | history
"""

from __future__ import annotations

import contextlib
import dataclasses
import datetime
import fcntl
import getpass
import hashlib
import json
import os
import sys
import tempfile
from pathlib import Path

from . import settings_catalog as catalog
from .settings import TradeConfigError, TradeSettings

POSITIVE = ('max_position_dollars', 'max_risk_per_trade', 'max_total_exposure', 'max_open_positions',
            'max_daily_loss', 'virtual_cash', 'short_risk_per_trade', 'short_max_margin', 'short_max_daily_loss',
            'hold_virtual_cash', 'hold_plan_dollars')


class SaveError(Exception):
    pass


class StaleError(SaveError):
    pass


def sha(text) -> str:
    return hashlib.sha1((text or '').encode()).hexdigest()


def _minutes(hhmm) -> int:
    h, m = str(hhmm).split(':')
    return int(h) * 60 + int(m)


def defaults() -> dict:
    return dataclasses.asdict(TradeSettings())


@dataclasses.dataclass
class Loaded:
    overrides: dict
    text: str | None
    digest: str


class Store:
    def __init__(self, settings_file, store_dir):
        self.path = Path(settings_file)
        self.root = Path(store_dir)

    @classmethod
    def default(cls, env=None):
        from oca_common import paths
        return cls(Path(paths.folder('trading', env)) / 'trade_settings.json',
                   Path(paths.folder('db', env)) / 'settings')

    def read(self) -> Loaded:
        try:
            text = self.path.read_text()
        except FileNotFoundError:
            return Loaded({}, None, sha(None))
        data = json.loads(text) if text.strip() else {}
        if 'paper_cash' in data and 'virtual_cash' not in data:
            data['virtual_cash'] = data.pop('paper_cash')
        return Loaded(data, text, sha(text))

    def effective(self, overrides: dict) -> dict:
        out = defaults()
        out.update(overrides)
        return out

    def check(self, overrides: dict, confirm_block: bool = False) -> list:
        """The problems (plain words) of a set of overrides; [] = good."""
        errors = []
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / 'trade_settings.json'
            p.write_text(json.dumps(overrides))
            try:
                TradeSettings.load(p)
            except (TradeConfigError, TypeError) as error:
                errors.append(str(error).replace(str(p), 'trade_settings.json'))
        eff = self.effective(overrides)
        try:
            times = [_minutes(eff[k]) for k in ('entry_start', 'entry_end', 'manage_end', 'flatten_at')]
            if not times[0] < times[1] <= times[2] < times[3]:
                errors.append('the times must run entry_start < entry_end <= manage_end < flatten_at')
        except (ValueError, KeyError):
            errors.append('entry_start, entry_end, manage_end and flatten_at must be HH:MM')
        for k in POSITIVE:
            v = eff.get(k)
            if not isinstance(v, (int, float)) or isinstance(v, bool) or v <= 0:
                errors.append('%s must be over 0' % k)
        if eff.get('max_risk_per_trade', 0) > eff.get('max_position_dollars', 0):
            errors.append('max_risk_per_trade must not be over max_position_dollars')
        if eff.get('downtrend_gate') == 'block' and not confirm_block:
            errors.append("downtrend_gate 'block' refuses entries: it stays 'record' until the owner's OK "
                          "(confirm it in the save dialog)")
        return errors

    def compact(self, values: dict) -> dict:
        """Only the keys that differ from the code defaults, in catalog order."""
        d = defaults()
        order = [s.key for s in catalog.catalog()]
        return {k: values[k] for k in order if k in values and values[k] != d.get(k)}

    @contextlib.contextmanager
    def _lock(self):
        self.root.mkdir(parents=True, exist_ok=True)
        with open(self.root / '.lock', 'w') as fh:
            fcntl.flock(fh, fcntl.LOCK_EX)
            yield

    def save(self, values: dict, loaded: Loaded, note: str, actor: str | None = None, confirm_block=False,
             now=None) -> dict:
        """Write the new settings (values: any set of keys; defaults are dropped). Returns the change record."""
        if not note.strip():
            raise SaveError('a note is needed: say why the settings change')
        new = self.compact(self.effective(values))
        problems = self.check(new, confirm_block)
        if problems:
            raise SaveError('; '.join(problems))
        with self._lock():
            cur = self.read()
            if cur.digest != loaded.digest:
                raise StaleError('trade_settings.json changed on disk since it was loaded: reload first')
            old_eff, new_eff = self.effective(cur.overrides), self.effective(new)
            changes = [{'key': k, 'old': old_eff.get(k), 'new': new_eff.get(k)}
                       for k in [s.key for s in catalog.catalog()] if old_eff.get(k) != new_eff.get(k)]
            if not changes:
                raise SaveError('nothing changed')
            now = now or datetime.datetime.now().astimezone()
            stamp = now.strftime('%Y%m%d_%H%M%S')
            if cur.text is not None:
                b = self.root / 'backups'
                b.mkdir(parents=True, exist_ok=True)
                (b / ('trade_settings.%s.json' % stamp)).write_text(cur.text)
            self.path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self.path.with_suffix('.json.tmp')
            tmp.write_text(json.dumps(new, indent=2) + '\n')
            os.replace(tmp, self.path)
            rec = {'time': now.isoformat(timespec='seconds'), 'actor': actor or getpass.getuser(),
                   'note': note.strip(), 'file': self.path.name, 'changes': changes,
                   'before': cur.overrides, 'after': new}
            with open(self.root / 'changes.jsonl', 'a') as fh:
                fh.write(json.dumps(rec, default=str) + '\n')
            return rec

    def history(self) -> list:
        out = []
        try:
            for line in open(self.root / 'changes.jsonl'):
                try:
                    out.append(json.loads(line))
                except ValueError:
                    continue
        except OSError:
            pass
        return out

    def restore(self, record: dict, note: str, actor=None, confirm_block=False) -> dict:
        """Put back the overrides a change record started from (its 'before'), as a new recorded change."""
        return self.save(dict(record.get('before') or {}), self.read(), note or 'restore %s' % record.get('time'),
                         actor, confirm_block=confirm_block)


def impact(values: dict) -> list:
    """What a set of settings means, in plain lines (the window's impact panel)."""
    e = defaults()
    e.update(values)
    lines = [
        'One full position costs at most $%s; a stop with every chunk filled loses at most $%s.' % (
            '{:,.0f}'.format(e['max_position_dollars']), '{:,.0f}'.format(e['max_risk_per_trade'])),
        'At most %d coins at once and $%s in use; the day stops (kill switch) at a $%s loss.' % (
            e['max_open_positions'], '{:,.0f}'.format(min(e['max_total_exposure'],
                                                          e['max_open_positions'] * e['max_position_dollars'])),
            '{:,.0f}'.format(e['max_daily_loss'])),
        'New entries %s-%s ET, orders managed until %s, everything sold at %s.' % (
            e['entry_start'], e['entry_end'], e['manage_end'], e['flatten_at']),
        'Weekends: %s.' % ('traded at the plan\'s size factor' if e['weekend_trading'] and e['use_plan_size_factor']
                           else 'traded at full size' if e['weekend_trading'] else 'no trading'),
        'Downtrend gate: %s.' % {'record': 'records only, entries go ahead', 'block': 'BLOCKS buys in a downtrend',
                                 'off': 'off'}[e['downtrend_gate']],
    ]
    if e['goal_enabled']:
        lines.append('AGBRF: $%s a %s on $%s of capital, %d entries a day, risk %s%% of capital at most.' % (
            '{:,.0f}'.format(e['goal_amount']), {'daily': 'day', 'weekly': 'week', 'monthly': 'month',
                                                 'yearly': 'year'}.get(e['goal_period'], e['goal_period']),
            '{:,.0f}'.format(e['goal_base_capital']), e['goal_trades_per_day'], '%g' % e['goal_max_risk_pct']))
    rt = e['maker_fee_pct'] + e['taker_fee_pct']
    lines.append('Fees: a maker buy and taker stop cost %.2f%% round trip, so a trade must move over %.2f%% '
                 'to break even.' % (rt, rt + e['slippage_pct']))
    per = {'daily': 'day', 'weekly': 'week', 'monthly': 'month', 'yearly': 'year'}
    m = '{:,.0f}'.format
    lines.append('LIVE (real money): $%s in use at most, $%s a position, %d at once, one order at most $%s, risk $%s a '
                 'trade, kill switch at a $%s loss, %d orders a day, goal $%s a %s on $%s (%s).' % (
                     m(e['live_max_total_exposure']), m(e['live_max_position_dollars']), e['live_max_open_positions'],
                     m(e['live_max_order_dollars']), m(e['live_max_risk_per_trade']), m(e['live_max_daily_loss']),
                     e['live_max_orders_per_day'], m(e['live_goal_amount']),
                     per.get(e['live_goal_period'], e['live_goal_period']), m(e['live_goal_base_capital']),
                     e['live_quote']))
    return lines


def main(argv=None) -> int:
    import argparse
    p = argparse.ArgumentParser(prog='python3 -m oca_trader.settings_store')
    p.add_argument('cmd', choices=['check', 'history'])
    args = p.parse_args(argv)
    st = Store.default()
    if args.cmd == 'check':
        cur = st.read()
        problems = st.check(cur.overrides, confirm_block=cur.overrides.get('downtrend_gate') == 'block')
        print('\n'.join(problems) or '%s: good (%d overrides)' % (st.path, len(cur.overrides)))
        return 1 if problems else 0
    for r in st.history():
        print('%s %s: %s (%s)' % (r['time'], r.get('actor'), r.get('note'),
                                  ', '.join('%s %s -> %s' % (c['key'], c['old'], c['new']) for c in r['changes'])))
    return 0


if __name__ == '__main__':
    sys.exit(main())
