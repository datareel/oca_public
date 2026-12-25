# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA core registry: which model cores exist, which one is production, and where each one's data lives.
Modeled on OSA's (osa_sip cores/registry.py), with the OCA models and the OCA rules. Same files as oca_prod.

  $OCA_DATA/cores/registry.json     {"version": 1, "production": "public",
                                     "cores": {"public": {"owner": "", "node": "", "added": "..."}, ...}}
  $OCA_DATA/cores/<name>/core.json  a core's manifest (MANIFEST_DEFAULTS)

No registry file = one core, 'public', production, its data root the main $OCA_DATA. Roles come only from the
registry's "production" key, so exactly one core is production.

Data roots: the production core uses the main root (screeners/cip, trading/, var/ ...); a dev core uses
$OCA_DATA/cores/<name>/ with the same layout. Selecting a core: --core NAME or OCA_CORE=NAME; env() gives the
variables that point every OCA program at the core's root (OCA_CORE_MAIN_DATA keeps the main root, so a child
process resolving again gets the same root, never cores/<name>/cores/<name>).

Run modes (owner 11/18: "in DEV will only use the virtual trader"):
  oca_public is DEV: every core here runs virtual (or replay). A manifest asking for paper or live is refused.
  In production (oca_prod) only the production core may run paper or live; a dev core is virtual there too.

Stages a core can keep, retune or replace, per model (shared with oca_prod):
  cip  universe, indicators, cip_score, daytrade, lists, intraday, regression, trading, risk
  tam  universe, indicators, tam_score, plans, regression, risk
  fam  universe, fundamentals, fam_score, plans, regression, risk

Promotion (set_production): only after the 23:55 ET flatten and before 01:00 ET, and only with no open position or
working order in the production root's trader ledgers for the day; --force overrides both. Phase 1 switches the
registry only: no data moves.

Standard library only. Run as a script: registry.py list | show NAME | env NAME | init NAME | promote NAME.
"""

import argparse
import copy
import datetime
import json
import os
import re
import sys
import tempfile

PUBLIC = 'public'
REGISTRY_FILE = 'registry.json'
MANIFEST_FILE = 'core.json'
CORES_DIR = 'cores'
NAME_RE = re.compile(r'^[a-z][a-z0-9_-]{0,31}$')
RESERVED = ('cores', 'all', 'none', 'main')
ROLES = ('production', 'dev')
RUN_MODES = ('live', 'paper', 'virtual', 'replay')
DEV_RUN_MODES = ('virtual', 'replay')
DATA_MODES = ('shadow', 'independent')
MODELS = ('cip', 'tam', 'fam')
STAGES = {
    'cip': ('universe', 'indicators', 'cip_score', 'daytrade', 'lists', 'intraday', 'regression', 'trading', 'risk'),
    'tam': ('universe', 'indicators', 'tam_score', 'plans', 'regression', 'risk'),
    'fam': ('universe', 'fundamentals', 'fam_score', 'plans', 'regression', 'risk'),
}
API_NAMES = ('virtual', 'coinbase')   # oca_apis.brokers.registry.API_NAMES (a test checks they match)
# This checkout's role: oca_public is development, so no core here may ask for paper or live
REPO_ROLE = 'dev'

MANIFEST_DEFAULTS = {
    'name': '',
    'owner': '',                  # the login user it belongs to ('' = everyone)
    'base': PUBLIC,               # the core it starts from; stages it does not change follow the base
    'version': 1,
    'models': ['cip'],            # the models this core runs
    'run_mode': 'virtual',        # live | paper (production core in oca_prod only) | virtual | replay
    'data_mode': 'shadow',        # shadow (production's inputs) | independent (its own runs)
    'node': '',                   # the machine it runs on (short host name); '' = nowhere
    'api': 'virtual',             # the broker API (virtual, coinbase)
    'market': 'spot',             # spot; futures comes with phase 10 (shorts)
    'cip_settings': [],           # CIP options put before the run's own, e.g. ["--candidates", "30"]
    'lists': {},                  # list sizes: daytrade_top
    'weights': {},                # scoring weights (empty = the base core's)
    'stages': {},                 # per model, per stage options: {"cip": {"cip_score": {...}}}
    'web': {},                    # {"upload": true}: its pages go to the server's oca_data/cores/<name>/
    'agent': {},                  # the AI agent cores (agent.py, check_agent): off by default; OSA's ai_trader keys
    'public_name': '',            # its code name on ocacore.com (owner 12/09/2026); the real name stays private
}
LIST_KEYS = ('daytrade_top',)
PRODUCTION_DEFAULTS = {'role': 'production', 'data_mode': 'independent'}
ROOT_VARS = {
    'OCA_DATA': '', 'OCAdata': '', 'OCAetc': 'etc', 'OCAdb': 'db', 'OCAvar': 'var', 'OCAproc': 'proc',
    'OCAlogs': 'logs', 'OCAscreeners': 'screeners', 'OCAprofiles': 'profiles', 'OCAtrading': 'trading',
}
PROMOTE_FROM = datetime.time(23, 55)   # after the flatten ...
PROMOTE_UNTIL = datetime.time(1, 0)    # ... until 01:00 ET


class CoreError(Exception):
    """An unknown core, a bad registry or manifest, or a refused promotion."""


def _atomic_write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix='.', suffix='.tmp', dir=os.path.dirname(path))
    with os.fdopen(fd, 'w') as f:
        f.write(text)
    os.replace(tmp, path)


def _read_json(path):
    try:
        with open(path) as f:
            return json.load(f)
    except ValueError as error:
        raise CoreError('cannot read %s: %s' % (path, error))


def main_data_dir(env=None):
    env = os.environ if env is None else env
    return os.path.abspath(os.path.expanduser(env.get('OCA_CORE_MAIN_DATA') or env.get('OCA_DATA')
                                              or env.get('OCAdata') or env.get('OCA_PROD_DATA') or '~/oca_data'))


def registry_path(main):
    return os.path.join(main, CORES_DIR, REGISTRY_FILE)


def check_name(name):
    if not isinstance(name, str) or not NAME_RE.match(name) or name in RESERVED:
        raise CoreError('bad core name %r: lower case letters, digits, - and _, starting with a letter, at most 32 '
                        '(not %s)' % (name, ', '.join(RESERVED)))
    return name


def default_registry():
    return {'version': 1, 'production': PUBLIC, 'cores': {PUBLIC: {'owner': '', 'node': ''}}}


def load_registry(main):
    path = registry_path(main)
    if not os.path.exists(path):
        return default_registry()
    data = _read_json(path)
    if not isinstance(data, dict) or not isinstance(data.get('cores'), dict) or not data['cores']:
        raise CoreError('%s: needs a "cores" object with at least one core' % path)
    for name, entry in data['cores'].items():
        check_name(name)
        if not isinstance(entry, dict):
            raise CoreError('%s: core %s must be an object' % (path, name))
    if data.get('production') not in data['cores']:
        raise CoreError('%s: production core %r is not in its cores' % (path, data.get('production')))
    return data


def save_registry(main, data):
    _atomic_write(registry_path(main), json.dumps(data, indent=2, sort_keys=True) + '\n')


def core_root(main, name, registry=None):
    registry = registry or load_registry(main)
    if name not in registry['cores']:
        raise CoreError('unknown core %r (cores: %s)' % (name, ', '.join(sorted(registry['cores']))))
    return main if name == registry['production'] else os.path.join(main, CORES_DIR, name)


def check_manifest(m, production, where=''):
    """Raise CoreError on a manifest the programs can't trust. production: is this the production core."""
    where = where or m.get('name', '?')
    unknown = sorted(set(m) - set(MANIFEST_DEFAULTS) - {'role'})
    if unknown:
        raise CoreError('%s: unknown manifest keys: %s' % (where, ', '.join(unknown)))
    if m['run_mode'] not in RUN_MODES:
        raise CoreError('%s: run_mode %r is not one of %s' % (where, m['run_mode'], ', '.join(RUN_MODES)))
    if m['run_mode'] not in DEV_RUN_MODES and (REPO_ROLE == 'dev' or not production):
        raise CoreError('%s: run_mode %s refused: %s' % (
            where, m['run_mode'], 'DEV (oca_public) runs virtual only' if REPO_ROLE == 'dev'
            else 'only the production core may run paper or live'))
    if m['data_mode'] not in DATA_MODES:
        raise CoreError('%s: data_mode %r is not one of %s' % (where, m['data_mode'], ', '.join(DATA_MODES)))
    if m['api'] not in API_NAMES:
        raise CoreError('%s: api %r is not one of %s' % (where, m['api'], ', '.join(API_NAMES)))
    if m['market'] not in ('spot', 'futures'):
        raise CoreError('%s: market must be spot or futures' % where)
    for model in m['models']:
        if model not in MODELS:
            raise CoreError('%s: unknown model %r (models: %s)' % (where, model, ', '.join(MODELS)))
    for model, stages in (m['stages'] or {}).items():
        if model not in MODELS:
            raise CoreError('%s: stages for unknown model %r' % (where, model))
        bad = sorted(set(stages) - set(STAGES[model]))
        if bad:
            raise CoreError('%s: unknown %s stages: %s' % (where, model, ', '.join(bad)))
    for key in m['lists']:
        if key not in LIST_KEYS:
            raise CoreError('%s: unknown list size %r' % (where, key))
    if not isinstance(m['cip_settings'], list) or not all(isinstance(x, str) for x in m['cip_settings']):
        raise CoreError('%s: cip_settings must be a list of strings' % where)
    if not isinstance(m['public_name'], str):
        raise CoreError('%s: public_name must be a string' % where)
    ag = m['agent']
    if not isinstance(ag, dict):
        raise CoreError('%s: agent must be an object' % where)
    check_agent(ag, where)
    if ag.get('enabled') is True and (production or m['run_mode'] != 'virtual') and ag.get('live_ok') is not True:
        raise CoreError('%s: the agent runs only on a dev core in virtual mode' % where)
    return m


def _hhmm(x):
    return isinstance(x, str) and len(x) == 5 and x[2] == ':' and x[:2].isdigit() and x[3:].isdigit() and \
        int(x[:2]) < 24 and int(x[3:]) < 60


def _number(v):
    return isinstance(v, (int, float)) and not isinstance(v, bool)


def check_agent(ag, where):
    """The agent block (oca_cores/agent.py; OSA's ai_trader keys, 11/25). Raises CoreError on a bad key or value."""
    for k, v in ag.items():
        if k in ('enabled', 'own_trades', 'live_ok', 'event_crypto_only', 'web_search'):
            if not isinstance(v, bool):
                raise CoreError('%s: agent.%s must be true or false' % (where, k))
        elif k == 'backend':
            if v not in ('claude_code', 'api', 'command'):
                raise CoreError('%s: agent.backend must be claude_code, api or command' % where)
        elif k == 'auth':
            if v not in ('api_key', 'cli'):
                raise CoreError('%s: agent.auth must be api_key or cli' % where)
        elif k == 'reply':
            if v not in ('file', 'stdout'):
                raise CoreError('%s: agent.reply must be file or stdout' % where)
        elif k in ('model', 'key_env', 'key_file'):
            if not isinstance(v, str):
                raise CoreError('%s: agent.%s must be a string' % (where, k))
        elif k == 'timeout_sec':
            if not isinstance(v, int) or isinstance(v, bool) or not 30 <= v <= 1800:
                raise CoreError('%s: agent.timeout_sec must be a whole number 30-1800' % where)
        elif k == 'every_min':
            if not isinstance(v, int) or isinstance(v, bool) or not 1 <= v <= 1440:
                raise CoreError('%s: agent.every_min must be a whole number 1-1440' % where)
        elif k == 'kill_if_net_negative_days':
            if v is not None and (not isinstance(v, int) or isinstance(v, bool) or not 1 <= v <= 365):
                raise CoreError('%s: agent.kill_if_net_negative_days must be a whole number 1-365' % where)
        elif k == 'max_cost_usd_per_day':
            if v is not None and (not _number(v) or not v > 0):
                raise CoreError('%s: agent.max_cost_usd_per_day must be a number above 0' % where)
        elif k == 'price_usd_per_mtok':
            if v is not None and (not isinstance(v, dict) or set(v) != {'in', 'out'} or
                                  not all(_number(x) and x >= 0 for x in v.values())):
                raise CoreError('%s: agent.price_usd_per_mtok must be {"in": number, "out": number}' % where)
        elif k == 'windows':
            # 11/27: a window may carry its own interval in minutes, ["HH:MM", "HH:MM", every_min]
            if not isinstance(v, list) or not all(
                    isinstance(w, list) and len(w) in (2, 3) and _hhmm(w[0]) and _hhmm(w[1]) and
                    (len(w) == 2 or (isinstance(w[2], int) and not isinstance(w[2], bool) and 1 <= w[2] <= 1440))
                    for w in v):
                raise CoreError('%s: agent.windows must be a list of ["HH:MM", "HH:MM"] (US Eastern)' % where)
        elif k == 'command':
            if not isinstance(v, list) or not all(isinstance(x, str) for x in v):
                raise CoreError('%s: agent.command must be a list of strings (an argv)' % where)
        else:
            raise CoreError("%s: unknown agent key '%s'" % (where, k))


def manifest(main, name, registry=None):
    """The core's manifest with the defaults filled in, checked; role from the registry."""
    registry = registry or load_registry(main)
    root = core_root(main, name, registry)
    production = name == registry['production']
    m = copy.deepcopy(MANIFEST_DEFAULTS)
    m['name'] = name
    if production:
        m.update(PRODUCTION_DEFAULTS)
    path = os.path.join(root if not production else os.path.join(main, CORES_DIR, name), MANIFEST_FILE)
    if os.path.exists(path):
        data = _read_json(path)
        if not isinstance(data, dict):
            raise CoreError('%s must be an object' % path)
        m.update({k: v for k, v in data.items() if k != 'role'})
    m['role'] = 'production' if production else 'dev'
    return check_manifest(m, production, path)


def resolve(name=None, env=None):
    """(name, root, manifest) of the selected core: name, else OCA_CORE, else the production core."""
    env = os.environ if env is None else env
    main = main_data_dir(env)
    registry = load_registry(main)
    name = name or env.get('OCA_CORE') or registry['production']
    check_name(name)
    return name, core_root(main, name, registry), manifest(main, name, registry)


def env(name=None, env_in=None):
    """The environment that points every OCA program at the core. Production = {} (nothing changes)."""
    env_in = os.environ if env_in is None else env_in
    main = main_data_dir(env_in)
    name, root, m = resolve(name, env_in)
    if m['role'] == 'production':
        return {}
    out = {'OCA_CORE': name, 'OCA_CORE_MAIN_DATA': main}
    for var, sub in ROOT_VARS.items():
        out[var] = os.path.join(root, sub) if sub else root
    return out


def init(main, name, owner='', node='', base=PUBLIC, now=None):
    """Add a dev core: registry entry + a manifest with the defaults. Refuses an existing name."""
    check_name(name)
    registry = load_registry(main)
    if name in registry['cores']:
        raise CoreError('core %s already exists' % name)
    if base not in registry['cores']:
        raise CoreError('unknown base core %r' % base)
    now = now or datetime.datetime.now(datetime.timezone.utc)
    registry['cores'][name] = {'owner': owner, 'node': node, 'added': now.strftime('%Y-%m-%dT%H:%M:%SZ')}
    m = copy.deepcopy(MANIFEST_DEFAULTS)
    m.update(name=name, owner=owner, node=node, base=base)
    root = os.path.join(main, CORES_DIR, name)
    _atomic_write(os.path.join(root, MANIFEST_FILE), json.dumps(m, indent=2, sort_keys=True) + '\n')
    save_registry(main, registry)
    return root


def _in_window(et_now):
    t = et_now.time()
    return t >= PROMOTE_FROM or t < PROMOTE_UNTIL


def open_positions(main, day):
    """Open positions or working orders in the production root's ledgers for an OCA day (trading/*/*/<day>.jsonl):
    a list of 'api/mode: product' strings. A ledger line with "open": true or "working": true counts."""
    found = []
    trading = os.path.join(main, 'trading')
    if not os.path.isdir(trading):
        return found
    for api in sorted(os.listdir(trading)):
        for mode in sorted(os.listdir(os.path.join(trading, api))) if os.path.isdir(os.path.join(trading, api)) else []:
            path = os.path.join(trading, api, mode, '%s.jsonl' % day.isoformat())
            if not os.path.exists(path):
                continue
            state = {}
            with open(path) as f:
                for line in f:
                    try:
                        rec = json.loads(line)
                    except ValueError:
                        continue
                    if rec.get('product_id'):
                        state[rec['product_id']] = bool(rec.get('open') or rec.get('working'))
            found += ['%s/%s: %s' % (api, mode, p) for p, is_open in sorted(state.items()) if is_open]
    return found


def set_production(main, name, et_now, force=False):
    """Make `name` the production core (registry only). et_now: an aware US Eastern datetime."""
    registry = load_registry(main)
    core_root(main, name, registry)
    if registry['production'] == name:
        return registry
    if not force:
        if not _in_window(et_now):
            raise CoreError('promotion only between %s and %s ET (after the flatten); --force overrides'
                            % (PROMOTE_FROM.strftime('%H:%M'), PROMOTE_UNTIL.strftime('%H:%M')))
        day = (et_now - datetime.timedelta(hours=1)).date() if et_now.time() < PROMOTE_UNTIL else et_now.date()
        held = open_positions(main, day)
        if held:
            raise CoreError('production still holds or works orders: %s; --force overrides' % ', '.join(held))
    registry['production'] = name
    save_registry(main, registry)
    return registry


def main(argv=None):
    p = argparse.ArgumentParser(prog='registry.py', description='OCA model cores')
    sub = p.add_subparsers(dest='cmd', required=True)
    sub.add_parser('list')
    for cmd in ('show', 'env'):
        sub.add_parser(cmd).add_argument('name', nargs='?')
    i = sub.add_parser('init')
    i.add_argument('name')
    i.add_argument('--owner', default='')
    i.add_argument('--node', default='')
    i.add_argument('--base', default=PUBLIC)
    pr = sub.add_parser('promote')
    pr.add_argument('name')
    pr.add_argument('--force', action='store_true')
    args = p.parse_args(argv)
    main_dir = main_data_dir()
    try:
        if args.cmd == 'list':
            reg = load_registry(main_dir)
            for name in sorted(reg['cores']):
                print('%-20s %s' % (name, 'production' if name == reg['production'] else 'dev'))
        elif args.cmd == 'show':
            print(json.dumps(resolve(args.name)[2], indent=2, sort_keys=True))
        elif args.cmd == 'env':
            for k, v in sorted(env(args.name).items()):
                print('export %s=%s' % (k, v))
        elif args.cmd == 'init':
            print(init(main_dir, args.name, args.owner, args.node, args.base))
        elif args.cmd == 'promote':
            from oca_common import clock
            set_production(main_dir, args.name, clock.to_et(), args.force)
            print('production core: %s' % args.name)
    except CoreError as error:
        print('error: %s' % error, file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
