# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA data flags (owner 11/18, OSA's scheme under ~/oca_data): who downloads the primary data, who writes which
oca_data folder, how DEV uses the databases, and who updates the websites. oca_prod reads the same files.

  $MAIN/flags/primary_download    ONE repo name (the first counts): the repo that downloads the market data and the
                                  news (oca_prod, or oca_public; downloads are expensive, never both)
  $MAIN/flags/writers/<folder>    the repos that may write that top-level oca_data folder
  $MAIN/flags/dev_databases       "readonly" (default): DEV reads PROD's databases and never writes them; a line
                                  "standalone NAME" gives DEV its own copy of that database in its own root, built
                                  from the data PROD downloaded (members may be added or removed for a test)
  $MAIN/flags/data_updates.log    a line when a job's answer changes: time, repo, job, what, result, why
  $MAIN/website/public.updaters, internal.updaters, updates.log   who may upload the public / internal pages

$MAIN is the main data root (OCA_CORE_MAIN_DATA, else OCA_DATA): flags are global, not per core. A file holds repo
names (oca_prod, oca_public, open_crypto), '#' lines are comments. No flag file = allowed (this repo's old behavior).
"""

from __future__ import annotations

import datetime
import os

REPO = 'oca_public'


def main_root(env=None):
    env = os.environ if env is None else env
    return os.path.abspath(os.path.expanduser(env.get('OCA_CORE_MAIN_DATA') or env.get('OCA_DATA')
                                              or env.get('OCAdata') or env.get('OCA_PROD_DATA') or '~/oca_data'))


def flags_dir(env=None):
    env = os.environ if env is None else env
    return env.get('OCA_FLAGS_DIR') or os.path.join(main_root(env), 'flags')


def _names(path):
    if not os.path.exists(path):
        return None
    out = []
    for line in open(path, encoding='utf-8'):
        line = line.split('#', 1)[0].replace(',', ' ').strip()
        out += line.split()
    return out


def primary_download(env=None):
    names = _names(os.path.join(flags_dir(env), 'primary_download'))
    return None if names is None else (names[0] if names else '')


def may_download(env=None):
    """True when this repo runs the primary download (or no flag says otherwise)."""
    who = primary_download(env)
    return who is None or who == REPO


def may_write(folder, env=None):
    names = _names(os.path.join(flags_dir(env), 'writers', folder))
    return names is None or REPO in names


def dev_databases(env=None):
    """('readonly' | 'missing', {standalone database names})."""
    path = os.path.join(flags_dir(env), 'dev_databases')
    if not os.path.exists(path):
        return 'missing', set()
    standalone = set()
    for line in open(path, encoding='utf-8'):
        parts = line.split('#', 1)[0].split()
        if len(parts) == 2 and parts[0] == 'standalone':
            standalone.add(parts[1])
    return 'readonly', standalone


def db_writable(database, env=None):
    """May DEV write this database's feed? Yes without the flag file (old behavior), or when it is standalone."""
    mode, standalone = dev_databases(env)
    return mode == 'missing' or database in standalone


def site_ok(site, env=None):
    names = _names(os.path.join(main_root(env), 'website', '%s.updaters' % site))
    return names is None or REPO in names


def log(job, what, result, why='', env=None):
    """One line in data_updates.log (only when the flags folder exists: no flags, no log)."""
    d = flags_dir(env)
    if not os.path.isdir(d):
        return
    try:
        with open(os.path.join(d, 'data_updates.log'), 'a') as f:
            f.write('%s %s %s %s %s %s\n' % (datetime.datetime.now().astimezone().strftime('%Y-%m-%dT%H:%M:%S'),
                                            REPO, job, what, result, why))
    except OSError:
        pass
