# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
OCA paths, from the environment that bash/env/set_vars.sh sets. Nothing else in OCA names a path or a host.

  OCA_DATA (or OCAdata)   the data root, default ~/oca_data
  OCA_HOME                the checkout, default the folder above python/
  OCA_NODE                the node name, default the short host name
  OCA_CORE                the selected model core ('' = production)

Each folder can be moved on its own with its set_vars name (OCAetc, OCAdb, OCAvar, OCAproc, OCAlogs, OCAcores,
OCAscreeners, OCAprofiles, OCAtrading), the same names the shell scripts use.
"""

import os
import socket

FOLDERS = {
    'etc': 'OCAetc', 'db': 'OCAdb', 'var': 'OCAvar', 'proc': 'OCAproc', 'logs': 'OCAlogs',
    'cores': 'OCAcores', 'screeners': 'OCAscreeners', 'profiles': 'OCAprofiles', 'trading': 'OCAtrading',
}


def data_root(env=None):
    """The OCA data root: OCA_DATA, else OCAdata, else ~/oca_data."""
    env = os.environ if env is None else env
    root = env.get('OCA_DATA') or env.get('OCAdata') or os.path.join(os.path.expanduser('~'), 'oca_data')
    return os.path.abspath(os.path.expanduser(root))


def home(env=None):
    """The checkout: OCA_HOME, else two folders above this file."""
    env = os.environ if env is None else env
    if env.get('OCA_HOME'):
        return os.path.abspath(env['OCA_HOME'])
    return os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))


def node(env=None):
    env = os.environ if env is None else env
    return env.get('OCA_NODE') or socket.gethostname().split('.')[0] or 'node'


def core(env=None):
    env = os.environ if env is None else env
    return env.get('OCA_CORE', '')


def folder(name, env=None):
    """One data folder (etc, db, var, proc, logs, cores, screeners, profiles, trading)."""
    if name not in FOLDERS:
        raise KeyError('unknown OCA folder: %s' % name)
    env = os.environ if env is None else env
    value = env.get(FOLDERS[name])
    if value:
        return os.path.abspath(os.path.expanduser(value))
    return os.path.join(data_root(env), name)


def db(store, env=None):
    """A database folder: <db>/<store>. Only object databases live under db/ (one tree, easy to exclude)."""
    return os.path.join(folder('db', env), store)


def day_folder(base, day):
    """base/YYYY-MM-DD for a datetime.date (day-organized output)."""
    return os.path.join(base, day.isoformat())


def desktop_config(env=None):
    """The OCA desktop apps' own files (the launcher's apps list): $XDG_CONFIG_HOME/oca, default ~/.config/oca."""
    env = os.environ if env is None else env
    base = env.get('XDG_CONFIG_HOME') or os.path.join(os.path.expanduser('~'), '.config')
    return os.path.join(base, 'oca')


def desktop_cache(env=None):
    """The OCA desktop apps' logs: $XDG_CACHE_HOME, default ~/.cache."""
    env = os.environ if env is None else env
    return env.get('XDG_CACHE_HOME') or os.path.join(os.path.expanduser('~'), '.cache')
