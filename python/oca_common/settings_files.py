# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The settings files the settings window edits next to trade_settings.json (owner 11/20: "everything needs to be
configurable so we make live adjustments at any time"; OSA's settings GUI carried over):

  model files     etc/oca_cip.json, oca_tam.json, oca_fam.json (oca_common/model_settings.py: read every run)
  manager files   etc/oca_cip_manager.json, oca_news_manager.json, oca_hold_manager/tam.json, oca_hold_manager/fam.json,
                  oca_trader_manager.json (DEV) or oca_trader_manager/<api>/<mode>.json (oca_prod's live units):
                  each manager reloads its file when it changes

Every file holds overrides only (a key equal to its default is left out). A save goes the trade settings' way
(oca_trader/settings_store.py, the same store and records): a note, a refusal when the file changed on disk since it
was loaded or the new values fail the checks, a backup of the old file under <store>/backups/<file>.<stamp>.json, an
atomic write, and one record in <store>/changes.jsonl ({time, actor, note, file, changes, before, after}; file is the
path under etc/, e.g. oca_cip.json or oca_hold_manager/tam.json). The store is $OCA_DATA/db/settings.
oca_prod's C++ settings window (cpp/ocamon/settings_store.h) writes the same files and records.

    python3 -m oca_common.settings_files catalog          the catalog as JSON (oca_prod's cpp/ocamon/settings_catalog.json)
    python3 -m oca_common.settings_files check            every file's problems
"""

from __future__ import annotations

import contextlib
import dataclasses
import datetime
import getpass
import hashlib
import json
import os
import re
import sys
import tempfile
from pathlib import Path

try:
    import fcntl
except ImportError:   # pragma: no cover
    fcntl = None

from oca_common import model_settings as MS

FIELD = re.compile(r'^    (\w+): (\w+) = (.+?)(?:\s+#\s?(.*))?$')
HEADING = re.compile(r'^    # (.+)$')
TIME_KEYS = ('flatten_time', 'flatten_at')
CHOICES = {'source': ('auto', 'coinbase', 'coingecko'), 'mode': ('virtual', 'paper', 'live_preview')}

# help for the model fields without a comment in their code
MODEL_HELP = {
    'quotes': 'quote currencies screened, e.g. USD, USDC',
    'include_stablecoins': 'screen stablecoins too (normally left out)',
    'daytrade_top': 'coins on the day trade top list',
    'daytrade_min_score': 'Day_Trade_Score a coin needs for the top list',
    'gainers_top': 'coins on each gainers list',
    'gainers_min_change': 'a gainer moved at least this fraction (0.02 = 2%) in 24 h',
    'keep_runs': 'run folders and logs kept',
    'history_days': 'daily bars fetched per coin',
    'min_bars': 'daily bars a coin needs to be scored',
    'top': 'coins on the top list',
    'min_score': 'score a coin needs for the top list',
    'max_hold_days': 'a plan ends after this many days',
    'cooldown_days': 'days before a sold coin can get a new plan',
    'min_quote_volume': '24 h dollar volume floor',
    'min_market_cap': 'market cap floor',
    'buy_days': 'BUY: daily closes to get the entry',
    'accumulate_days': 'ACCUMULATE: days to build the position',
    'review_days': 'a held plan is reviewed this often',
    'flatten_time': 'US Eastern: the day trade plans run to this time (the trader\'s flatten)',
}

# the manager keys: (kind, help); 'json' = a list edited as JSON
MANAGER_KEYS = {
    'cadence_min': ('int', 'minutes between CIP runs (the cip, cip_feed, cone_forecast chain)'),
    'catchup_min': ('int', 'a slot missed by up to this many minutes still runs'),
    'timeout_sec': ('int', 'a job running longer is stopped'),
    'follow_every_min': ('int', 'minutes between market_follow runs (0 = off)'),
    'follow_offset_min': ('int', 'market_follow minute offset'),
    'shorts_enabled': ('bool', 'run the shorts scan (CIP) or the short trader cycle (trader)'),
    'daily': ('json', 'daily jobs: [{"at": "HH:MM", "jobs": [...], "days": [weekday 0=Mon ...]}]'),
    'api': ('str', 'the broker api (coinbase)'),
    'mode': ('choice', 'the trader mode this unit runs (live is refused in this version)'),
    'cycle_sec': ('int', 'seconds between trader cycles'),
    'flatten_at': ('time', 'US Eastern: the daily flatten'),
    'every_min': ('int', 'minutes between runs'),
    'offset_min': ('int', 'minute offset of the runs'),
    'tasks': ('json', 'repeating jobs: [{"every_min": N, "offset_min": N, "jobs": [...]}]'),
}
MANAGER_JOBS = ('market_follow', 'cip', 'cip_feed', 'shorts_scan', 'cone_forecast', 'market_import', 'validate',
                'cone_score', 'regression_fit', 'cone_fit', 'trader_cycle', 'shorts_cycle', 'flatten', 'tam', 'fam',
                'news', 'check', 'patterns', 'tam_cone_forecast', 'fam_cone_forecast', 'tam_cone_fit', 'fam_cone_fit',
                'db_import', 'archive', 'site_export')


class SaveError(Exception):
    pass


class StaleError(SaveError):
    pass


def sha(text) -> str:
    return hashlib.sha1((text or '').encode()).hexdigest()


@dataclasses.dataclass
class Setting:
    key: str
    group: str
    kind: str          # float, int, bool, str, time, choice, list (strings), json
    default: object
    help: str


def _model_catalog(cls, keys=None) -> list:
    import inspect
    src = inspect.getsource(cls).splitlines()
    allowed = list(keys) if keys else [f.name for f in dataclasses.fields(cls)]
    defaults = cls()
    out, group = {}, 'Settings'
    for line in src[1:]:
        m = FIELD.match(line)
        if m:
            key, typ = m.group(1), m.group(2)
            if key in allowed:
                kind = {'float': 'float', 'int': 'int', 'bool': 'bool', 'tuple': 'list'}.get(typ, 'str')
                kind = 'choice' if key in CHOICES else 'time' if key in TIME_KEYS else kind
                d = getattr(defaults, key)
                out[key] = Setting(key, group, kind, list(d) if isinstance(d, tuple) else d,
                                   (m.group(4) or MODEL_HELP.get(key, '')).strip())
            continue
        m = HEADING.match(line)
        if m:
            group = re.split(r'[(:]', m.group(1).strip())[0].strip().rstrip('.') or group
    return [out[k] for k in allowed if k in out]


def _cls(name):
    if name == 'oca_cip':
        from oca_cip.config import Settings
        return Settings, MS.CIP_KEYS
    if name == 'oca_tam':
        from oca_tam.model import TamSettings
        return TamSettings, None
    from oca_fam.model import FamSettings
    return FamSettings, None


def _manager_defaults(kind, prod=False):
    from oca_managers.manager import DEFAULTS
    d = json.loads(json.dumps(DEFAULTS[kind]))
    if prod and kind == 'oca_cip_manager':     # oca_prod's daily jobs (db_import, market_import, archive): the C++ defaults
        d['daily'] = [{'at': '00:05', 'jobs': ['market_import']}, {'at': '00:15', 'jobs': ['db_import']},
                      {'at': '00:40', 'jobs': ['validate', 'cone_score']},
                      {'at': '01:00', 'jobs': ['regression_fit', 'cone_fit', 'tam_cone_fit', 'fam_cone_fit']},
                      {'at': '01:10', 'jobs': ['archive']}, {'at': '02:20', 'days': [6], 'jobs': ['patterns']},
                      {'at': '23:58', 'jobs': ['site_export']}]
    return d


@dataclasses.dataclass
class FileSpec:
    file: str          # the path under etc/
    title: str         # the window's tab or list name
    kind: str          # model | manager
    name: str          # model_settings name (oca_cip) or manager kind (oca_cip_manager, oca_hold_manager/tam)
    settings: list


def files(prod=False, units=('virtual',)) -> list:
    """Every settings file the window edits. prod: oca_prod's trader units (etc/oca_trader_manager/<api>/<mode>.json
    for each non-virtual unit, etc/oca_trader_manager.json for virtual)."""
    out = []
    for name, title in (('oca_cip', 'CIP model'), ('oca_tam', 'TAM model'), ('oca_fam', 'FAM model')):
        cls, keys = _cls(name)
        out.append(FileSpec(name + '.json', title, 'model', name, _model_catalog(cls, keys)))
    mans = [('oca_cip_manager.json', 'CIP manager', 'oca_cip_manager'),
            ('oca_hold_manager/tam.json', 'TAM manager', 'oca_hold_manager/tam'),
            ('oca_hold_manager/fam.json', 'FAM manager', 'oca_hold_manager/fam'),
            ('oca_news_manager.json', 'News manager', 'oca_news_manager')]
    for u in units:
        mans.append(('oca_trader_manager.json' if u == 'virtual' else 'oca_trader_manager/coinbase/%s.json' % u,
                     'Trader manager (%s)' % u, 'oca_trader_manager'))
    for f, title, kind in mans:
        d = _manager_defaults(kind, prod)
        sets = []
        for k, v in d.items():
            mk, help_ = MANAGER_KEYS.get(k, ('json', ''))
            sets.append(Setting(k, title, mk, v, help_))
        out.append(FileSpec(f, title, 'manager', kind, sets))
    return out


def unit_defaults(spec: FileSpec) -> dict:
    d = {s.key: s.default for s in spec.settings}
    if spec.kind == 'manager' and spec.name == 'oca_trader_manager' and '/' in spec.file:
        d['mode'] = spec.file.rsplit('/', 1)[1][:-5]          # each unit's own mode by default
    return d


def _hhmm(v):
    return isinstance(v, str) and re.fullmatch(r'([01]\d|2[0-3]):[0-5]\d', v) is not None


def check(spec: FileSpec, overrides: dict) -> list:
    """The problems (plain words) of a file's overrides; [] = good. Model files: the run's own rules
    (model_settings.parse) and a few sanity checks; manager files: the C++ manager's load_config checks."""
    if not isinstance(overrides, dict):
        return ['the file must hold a JSON object']
    errors = []
    eff = unit_defaults(spec)
    eff.update(overrides)
    if spec.kind == 'model':
        cls, keys = _cls(spec.name)
        try:
            MS.parse(overrides, cls, keys)
        except MS.SettingsFileError as error:
            return [str(error)]
        for s in spec.settings:
            v = eff[s.key]
            if s.kind == 'int' and s.key not in ('min_bars',) and v < (0 if s.key in ('candidates',) else 1):
                errors.append('%s must be %s' % (s.key, 'over 0' if s.key != 'candidates' else '0 or more'))
            if s.kind == 'float' and v < 0:
                errors.append('%s must not be negative' % s.key)
            if s.kind == 'time' and not _hhmm(v):
                errors.append('%s must be a US Eastern time HH:MM' % s.key)
            if s.kind == 'choice' and v not in CHOICES[s.key]:
                errors.append('%s must be one of %s' % (s.key, ', '.join(CHOICES[s.key])))
            if s.kind == 'list' and not v and s.key == 'quotes':
                errors.append('quotes needs at least one quote currency')
        return errors
    unknown = sorted(set(overrides) - {s.key for s in spec.settings})
    if unknown:
        return ['unknown keys: %s' % ', '.join(unknown)]
    for k in ('cadence_min', 'catchup_min', 'timeout_sec', 'cycle_sec', 'every_min', 'offset_min', 'follow_every_min',
              'follow_offset_min'):
        if k in eff and (isinstance(eff[k], bool) or not isinstance(eff[k], int) or eff[k] < 0):
            errors.append('%s must be a whole number' % k)
        elif k in ('cadence_min', 'every_min', 'cycle_sec') and k in eff and eff[k] == 0:
            errors.append('%s must be above 0' % k)
    for k in ('shorts_enabled',):
        if k in eff and not isinstance(eff[k], bool):
            errors.append('%s must be true or false' % k)

    def jobs_ok(js, where):
        if not isinstance(js, list) or not js:
            errors.append('%s: jobs must be a list of job names' % where)
            return
        for j in js:
            if j not in MANAGER_JOBS:
                errors.append('%s: unknown job %s' % (where, json.dumps(j)))
    if 'daily' in eff:
        if not isinstance(eff['daily'], list):
            errors.append('daily must be a list')
        else:
            for d in eff['daily']:
                if not isinstance(d, dict) or not _hhmm(d.get('at')):
                    errors.append('daily: each entry needs "at": "HH:MM"')
                    continue
                jobs_ok(d.get('jobs'), 'daily ' + d['at'])
                if 'days' in d and (not isinstance(d['days'], list) or
                                    any(not isinstance(x, int) or isinstance(x, bool) or not 0 <= x <= 6
                                        for x in d['days'])):
                    errors.append('daily %s: days must be weekdays 0 (Monday) to 6 (Sunday)' % d['at'])
    if 'tasks' in eff:
        if not isinstance(eff['tasks'], list):
            errors.append('tasks must be a list')
        else:
            for t in eff['tasks']:
                if not isinstance(t, dict) or not isinstance(t.get('every_min'), int) or t['every_min'] <= 0:
                    errors.append('tasks: every_min must be a whole number above 0')
                    continue
                jobs_ok(t.get('jobs'), 'tasks')
    if 'flatten_at' in eff and not _hhmm(eff['flatten_at']):
        errors.append('flatten_at must be a US Eastern time HH:MM')
    if spec.name == 'oca_trader_manager':
        unit = unit_defaults(spec)['mode']
        if eff.get('mode') not in ('virtual', 'paper', 'live_preview'):
            errors.append('mode must be virtual, paper or live_preview (live is refused in this version)')
        elif eff.get('mode') != unit:
            errors.append('mode must stay %s (this unit\'s mode)' % unit)
    return errors


@dataclasses.dataclass
class Loaded:
    overrides: dict
    text: str | None
    digest: str


class FileStore:
    def __init__(self, spec: FileSpec, etc_dir, store_dir):
        self.spec = spec
        self.path = Path(etc_dir) / spec.file
        self.root = Path(store_dir)

    @classmethod
    def default(cls, spec, env=None):
        from oca_common import paths
        return cls(spec, paths.folder('etc', env), Path(paths.folder('db', env)) / 'settings')

    def read(self) -> Loaded:
        try:
            text = self.path.read_text()
        except FileNotFoundError:
            return Loaded({}, None, sha(None))
        try:
            data = json.loads(text) if text.strip() else {}
        except ValueError:
            data = {}
        return Loaded(data if isinstance(data, dict) else {}, text, sha(text))

    def effective(self, overrides: dict) -> dict:
        out = unit_defaults(self.spec)
        out.update(overrides)
        return out

    def compact(self, values: dict) -> dict:
        d = unit_defaults(self.spec)
        order = [s.key for s in self.spec.settings]
        return {k: values[k] for k in order if k in values and values[k] != d.get(k)}

    def check(self, overrides: dict) -> list:
        return check(self.spec, overrides)

    @contextlib.contextmanager
    def _lock(self):
        self.root.mkdir(parents=True, exist_ok=True)
        with open(self.root / '.lock', 'w') as fh:
            if fcntl:
                fcntl.flock(fh, fcntl.LOCK_EX)
            yield

    def save(self, values: dict, loaded: Loaded, note: str, actor=None, now=None) -> dict:
        if not note.strip():
            raise SaveError('a note is needed: say why the settings change')
        new = self.compact(self.effective(values))
        problems = self.check(new)
        if problems:
            raise SaveError('; '.join(problems))
        with self._lock():
            cur = self.read()
            if cur.digest != loaded.digest:
                raise StaleError('%s changed on disk since it was loaded: reload first' % self.spec.file)
            old_eff, new_eff = self.effective(cur.overrides), self.effective(new)
            changes = [{'key': s.key, 'old': old_eff.get(s.key), 'new': new_eff.get(s.key)}
                       for s in self.spec.settings if old_eff.get(s.key) != new_eff.get(s.key)]
            if not changes:
                raise SaveError('nothing changed')
            now = now or datetime.datetime.now().astimezone()
            stamp = now.strftime('%Y%m%d_%H%M%S')
            if cur.text is not None:
                b = self.root / 'backups'
                b.mkdir(parents=True, exist_ok=True)
                (b / ('%s.%s.json' % (self.spec.file[:-5].replace('/', '_'), stamp))).write_text(cur.text)
            self.path.parent.mkdir(parents=True, exist_ok=True)
            tmp = self.path.with_suffix('.json.tmp')
            tmp.write_text(json.dumps(new, indent=2) + '\n')
            os.replace(tmp, self.path)
            rec = {'time': now.isoformat(timespec='seconds'), 'actor': actor or getpass.getuser(),
                   'note': note.strip(), 'file': self.spec.file, 'changes': changes,
                   'before': cur.overrides, 'after': new}
            with open(self.root / 'changes.jsonl', 'a') as fh:
                fh.write(json.dumps(rec, default=str) + '\n')
            return rec

    def restore(self, record: dict, note: str, actor=None) -> dict:
        return self.save(dict(record.get('before') or {}), self.read(), note or 'restore %s' % record.get('time'),
                         actor)


def history(store_dir) -> list:
    """Every recorded change of every settings file (trade_settings.json too), oldest first."""
    out = []
    try:
        with open(Path(store_dir) / 'changes.jsonl') as fh:
            for line in fh:
                try:
                    out.append(json.loads(line))
                except ValueError:
                    continue
    except OSError:
        pass
    return out


def impact(spec: FileSpec, values: dict) -> list:
    """What a file's settings mean, in plain lines (the window's impact panel)."""
    e = unit_defaults(spec)
    e.update(values)
    n = spec.name
    if n == 'oca_cip':
        return ['Screens %s coins with at least $%s of 24 h volume%s; the best %d get the full analysis (plus %s).' % (
                    '/'.join(e['quotes']), '{:,.0f}'.format(e['min_quote_volume']),
                    ' and a price over %g' % e['min_price'] if e['min_price'] else '', e['candidates'],
                    ', '.join(e['always']) or 'nothing always'),
                'LONG / SHORT WATCH at a CIP score of %g; day trade top %d at a Day_Trade_Score of %g.' % (
                    e['min_score'], e['daytrade_top'], e['daytrade_min_score']),
                'Liquidity warning past a %g%% spread or under $%s of depth; order books %s.' % (
                    e['max_spread_pct'], '{:,.0f}'.format(e['min_depth_usd']), 'fetched' if e['book'] else 'not fetched'),
                'Plans run to %s ET; weekends at %g of normal size.' % (e['flatten_time'], e['weekend_size'])]
    if n in ('oca_tam', 'oca_fam'):
        lines = ['Looks at the %d %s coins with at least $%s of 24 h volume%s.' % (
                     e['pool'], 'most traded' if n == 'oca_tam' else 'largest', '{:,.0f}'.format(e['min_quote_volume']),
                     ' and a $%s market cap' % '{:,.0f}'.format(e['min_market_cap']) if n == 'oca_fam' else ''),
                 'Top %d at a score of %g; a plan lasts at most %d days, then %d days of cooldown.' % (
                     e['top'], e['min_score'], e['max_hold_days'], e['cooldown_days'])]
        if n == 'oca_tam':
            lines.append('Stops at most %g%% under the entry.' % (100 * e['max_stop_pct']))
        return lines
    if n == 'oca_cip_manager':
        return ['CIP runs every %d minutes (%d a day)%s; market_follow every %s minutes.' % (
                    e['cadence_min'], 1440 // max(1, e['cadence_min']), ' with the shorts scan' if e['shorts_enabled'] else '',
                    e['follow_every_min'] or 'never'),
                'Daily: ' + '; '.join('%s %s' % (d.get('at'), ', '.join(d.get('jobs', []))) for d in e.get('daily', []))]
    if n.startswith('oca_hold_manager/'):
        return ['%s runs every %d minutes at offset %d (%d a day).' % (
            n.split('/')[1].upper(), e['every_min'], e['offset_min'], 1440 // max(1, e['every_min']))]
    if n == 'oca_news_manager':
        return ['; '.join('%s every %d minutes' % (', '.join(t.get('jobs', [])), t.get('every_min', 0))
                          for t in e.get('tasks', []))]
    if n == 'oca_trader_manager':
        return ['The %s trader cycles every %d seconds%s and flattens at %s ET.' % (
            e['mode'], e['cycle_sec'], ' with the short trader' if e['shorts_enabled'] else '', e['flatten_at'])]
    return []


def catalog_json(prod_units=('virtual', 'live_preview')) -> dict:
    """The catalog as JSON for oca_prod's C++ settings window: the trade settings and every file here."""
    from oca_trader import settings_catalog as tc
    trade = [{'key': s.key, 'group': s.group, 'kind': s.kind, 'default': s.default, 'help': s.help,
              'risk': s.risk, 'live_only': s.live_only} for s in tc.catalog()]
    fl = [{'file': f.file, 'title': f.title, 'kind': f.kind, 'name': f.name,
           'settings': [{'key': s.key, 'group': s.group, 'kind': s.kind, 'default': s.default, 'help': s.help}
                        for s in f.settings]} for f in files(True, prod_units)]
    return {'trade': trade, 'trade_choices': {k: list(v) for k, v in tc.CHOICES.items()},
            'choices': {k: list(v) for k, v in CHOICES.items()}, 'manager_jobs': list(MANAGER_JOBS), 'files': fl}


def main(argv=None) -> int:
    import argparse
    p = argparse.ArgumentParser(prog='python3 -m oca_common.settings_files')
    p.add_argument('cmd', choices=['catalog', 'check'])
    args = p.parse_args(argv)
    if args.cmd == 'catalog':
        print(json.dumps(catalog_json(), indent=1))
        return 0
    bad = 0
    for spec in files():
        st = FileStore.default(spec)
        cur = st.read()
        probs = st.check(cur.overrides)
        bad += bool(probs)
        print('%s: %s' % (st.path, '; '.join(probs) if probs else 'good (%d overrides)' % len(cur.overrides)
                          if cur.text is not None else 'no file (defaults)'))
    return 1 if bad else 0


if __name__ == '__main__':
    sys.exit(main())
