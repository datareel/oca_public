# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Live model settings files (owner 11/20: "everything needs to be configurable so we make live adjustments at any
time"): $OCA_DATA/etc/oca_cip.json, oca_tam.json and oca_fam.json in the root a run uses (a dev core reads its own
cores/<name>/etc/). Shared with oca_prod (same file names, keys and rules).

  read at the start of every run    no restart: the next run uses the edited file
  keys                              the settings dataclass field names (KEYS below); a key left out keeps its default
  precedence                        command line flags given, then the file, then the code defaults
  a bad file                        an unknown key or a wrong type refuses the WHOLE file: the run logs an ERROR line
                                    and keeps the defaults (plus its flags); var/oca_settings_problems.json records
                                    the problem (the process check shows a WARN) until the file is good again
  types                             int: a whole number; float: a number; bool: true / false; str: a string;
                                    tuple fields (quotes, always): a JSON array of strings
"""

from __future__ import annotations

import dataclasses
import datetime
import json
import logging
import os

PROBLEMS_FILE = 'oca_settings_problems.json'

# the keys a file may set (CIP: not site_url or extra)
CIP_KEYS = ('source', 'quotes', 'min_quote_volume', 'min_price', 'include_stablecoins', 'candidates', 'always',
            'hourly_days', 'min_bars', 'fresh_bars', 'breakout_hours', 'min_score', 'daytrade_top',
            'daytrade_min_score', 'daytrade_lookback', 'peak_threshold', 'peak_soon_hours', 'max_spread_pct',
            'min_depth_usd', 'book', 'gainers_top', 'gainers_min_change', 'flatten_time', 'weekend_size', 'keep_runs')


class SettingsFileError(ValueError):
    pass


def _check(name, value, default, kind=None):
    """The value converted for the field, or SettingsFileError with a plain reason. kind: the field's annotated type
    ('float' for min_quote_volume = 1_000_000: a whole-number default does not make the field a whole number)."""
    if kind == 'float' and not isinstance(default, bool):
        default = float(default)
    if isinstance(default, bool):
        if not isinstance(value, bool):
            raise SettingsFileError('%s must be true or false' % name)
        return value
    if isinstance(default, int):
        if isinstance(value, bool) or not isinstance(value, int):
            raise SettingsFileError('%s must be a whole number' % name)
        return value
    if isinstance(default, float):
        if isinstance(value, bool) or not isinstance(value, (int, float)):
            raise SettingsFileError('%s must be a number' % name)
        return float(value)
    if isinstance(default, str):
        if not isinstance(value, str):
            raise SettingsFileError('%s must be a string' % name)
        return value
    if isinstance(default, tuple):
        if not isinstance(value, list) or not all(isinstance(x, str) for x in value):
            raise SettingsFileError('%s must be a JSON array of strings' % name)
        return tuple(value)
    raise SettingsFileError('%s cannot be set from the file' % name)


def parse(doc, cls, keys=None) -> dict:
    """{field: value} of a settings file's JSON object, or SettingsFileError (the whole file is refused)."""
    if not isinstance(doc, dict):
        raise SettingsFileError('the file must hold a JSON object')
    defaults = cls()
    allowed = list(keys) if keys else [f.name for f in dataclasses.fields(cls)]
    unknown = sorted(set(doc) - set(allowed))
    if unknown:
        raise SettingsFileError('unknown keys: %s' % ', '.join(unknown))
    kinds = {f.name: (f.type if isinstance(f.type, str) else getattr(f.type, '__name__', '')) for f in dataclasses.fields(cls)}
    return {k: _check(k, doc[k], getattr(defaults, k), kinds.get(k)) for k in allowed if k in doc}


def _problems_path(root):
    return os.path.join(root, 'var', PROBLEMS_FILE)


def _record(root, name, error, path):
    """Keep var/oca_settings_problems.json current: {file name: {path, error, time}}; a good file drops its entry."""
    p = _problems_path(root)
    try:
        doc = json.load(open(p, encoding='utf-8'))
        if not isinstance(doc, dict):
            doc = {}
    except (OSError, ValueError):
        doc = {}
    if error:
        doc[name] = {'path': path, 'error': error,
                     'time': datetime.datetime.now().astimezone().isoformat(timespec='seconds')}
    elif name not in doc:
        return
    else:
        doc.pop(name)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = p + '.tmp'
    with open(tmp, 'w', encoding='utf-8') as f:
        json.dump(doc, f, indent=1, sort_keys=True)
    os.replace(tmp, p)


def load(root, name, cls, keys=None, cli=None, log=None):
    """The settings for a run: cls defaults, then $root/etc/<name>.json, then cli ({field: value} of the flags
    given). Returns (settings, problem or ''). A bad file is logged, recorded and ignored."""
    log = log or logging.getLogger('oca_settings')
    path = os.path.join(str(root), 'etc', name + '.json')
    values, problem = {}, ''
    if os.path.exists(path):
        try:
            with open(path, encoding='utf-8') as f:
                doc = json.load(f)
            values = parse(doc, cls, keys)
            log.info("settings: %s (%d keys)", path, len(values))
        except (OSError, ValueError) as error:          # SettingsFileError and JSON errors are ValueErrors
            problem = str(error)
            values = {}
            log.error("settings file %s refused, the defaults are used: %s", path, problem)
    try:
        _record(str(root), name, problem, path)
    except OSError:
        pass
    values.update(cli or {})
    return dataclasses.replace(cls(), **values), problem


GIVEN = object()


def given(parser, argv, dests) -> dict:
    """{dest: value} of the flags actually on the command line (argparse fills a default only when the namespace
    lacks the attribute, so a pre-filled marker shows which ones were given)."""
    import argparse
    ns = argparse.Namespace(**{d: GIVEN for d in dests})
    args, _ = parser.parse_known_args(argv, ns)
    return {d: getattr(args, d) for d in dests if getattr(args, d) is not GIVEN}
