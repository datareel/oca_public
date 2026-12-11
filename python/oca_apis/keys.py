# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
API keys, from the environment only, and only ever filled from the encrypted secrets database (EPDB), the same key
setup as OSA (owner 11/19: "The keys go in an encrypted database", "need to use EPDB for the keys and on AWS it
unlocks using the KMS"):

  automate/drsecrets.sh   the EPDB database ~/.drsecrets/drtrade_secrets.ehd (master key on the workstation, the
                          host's RSA slot unlocked through AWS KMS on AWS); one record per service (GROUPS below)
  automate/oca_keys.sh    sourced by automate/oca_run.sh for the jobs whose sources take a key: exports the group's
                          variables into that job's environment, nowhere else

There is no plain-text key file and no fallback: a variable the database lacks stays unset and its source reports
"not configured". Keys are never printed, logged, put on a command line or written anywhere by OCA. Market data
never needs a key (public endpoints); trading keys exist only in production (oca_prod).

  python3 -m oca_apis.keys status        which variables the environment and the database have (names only)
  python3 -m oca_apis.keys set VAR       one variable into the database, typed at a hidden prompt (dry run
                                         unless --apply; needs the workstation's master key)
"""

from __future__ import annotations

import os
import subprocess
import sys

# group -> [(variable, EPDB field number, record)]: the same lines as automate/drsecrets.sh's map
GROUPS = {
    'coinbase': [('COINBASE_API_KEY', 2, 'coinbase/view'), ('COINBASE_API_SECRET', 8, 'coinbase/view')],
    # no coinbase-trade: the trading key is oca_prod's only, DEV never loads it (review 11/21 S7)
    'crypto-news': [('CRYPTOPANIC_API_KEY', 3, 'crypto-news/cryptopanic'),
                    ('CRYPTOCOMPARE_API_KEY', 3, 'crypto-news/cryptocompare')],
    'coingecko': [('COINGECKO_API_KEY', 3, 'coingecko')],
    'coinmarketcap': [('COINMARKETCAP_API_KEY', 3, 'coinmarketcap')],
    'freecryptoapi': [('FREECRYPTOAPI_API_KEY', 3, 'freecryptoapi')],
    'gemini': [('GEMINI_API_KEY', 3, 'oca/gemini/ai/trader')],
}
FIELD_NAMES = {2: 'username', 3: 'password', 8: 'notes'}
HERE = os.path.dirname(os.path.abspath(__file__))
DRSECRETS = os.path.normpath(os.path.join(HERE, '..', '..', 'automate', 'drsecrets.sh'))


def load_json_key(api, env=None):
    """(key, secret) from <API>_API_KEY + <API>_API_SECRET, or (None, None). '\\n' in a secret is a newline (a PEM
    key kept in one EPDB field)."""
    env = os.environ if env is None else env
    k = env.get('%s_API_KEY' % api.upper(), '').strip()
    s = env.get('%s_API_SECRET' % api.upper(), '').strip()
    if k and s:
        return k, s.replace('\\n', '\n')
    return None, None


def load_token(api, env=None):
    """A single-string key (CoinGecko demo key, CryptoPanic, CryptoCompare): <API>_API_KEY from the environment, else
    OCA's encrypted key store (oca_keys set <api>; oca_keys.key_source), or None. A given env dict is the only source."""
    name = '%s_API_KEY' % api.upper()
    if env is not None:
        return env.get(name, '').strip() or None
    from oca_keys import key_source
    return key_source.secret(name)[0].strip() or None


def _run(argv, data=None, timeout=60):
    return subprocess.run(argv, input=data, stdin=None if data is not None else subprocess.DEVNULL,
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, universal_newlines=True, timeout=timeout)


def store_state(groups=None, runner=None):
    """{variable: 'set' | 'missing'} from `drsecrets.sh check GROUP...` (names only), or {'_error': why}."""
    run = runner or _run
    try:
        res = run([DRSECRETS, 'check'] + list(groups or GROUPS))
    except (OSError, subprocess.SubprocessError) as e:
        return {'_error': str(e)}
    out = {}
    for line in (res.stdout or '').splitlines():
        parts = line.split()
        if len(parts) >= 5 and parts[0] in GROUPS:
            out[parts[1]] = parts[-1]
    if not out:
        last = (res.stderr or res.stdout or 'exit %s' % res.returncode).strip().splitlines()
        out['_error'] = last[-1] if last else 'no answer'
    return out


def status(env=None, runner=None):
    """([(group, variable, record, in the database yes/no/?, in the environment yes/no)], why the database is
    unreadable or '')."""
    env = os.environ if env is None else env
    store = store_state(runner=runner)
    rows = []
    for g, fields in GROUPS.items():
        for var, _, record in fields:
            s = '?' if '_error' in store else ('yes' if store.get(var) == 'set' else 'no')
            rows.append((g, var, record, s, 'yes' if env.get(var) else 'no'))
    return rows, store.get('_error', '')


def conf(path=None):
    """drsecrets.conf (KEY=value, no secrets): the tool, the database and the master key file."""
    d = os.environ.get('DRSECRETS_DIR') or os.path.expanduser('~/.drsecrets')
    out = {'DRSECRETS_DIR': d}
    try:
        with open(path or os.path.join(d, 'drsecrets.conf'), encoding='utf-8') as f:
            for line in f:
                line = line.strip()
                if line and not line.startswith('#') and '=' in line:
                    k, v = line.split('=', 1)
                    out[k.strip()] = os.path.expandvars(os.path.expanduser(v.strip().strip('"\'')))
    except OSError:
        pass
    out.setdefault('DRSECRETS_DB', os.path.join(d, 'drtrade_secrets.ehd'))
    out.setdefault('EPDB_AUTH_TOOL', 'epdb_auth_tool')
    return out


def _escape(value):
    return value.replace('\\', '\\\\').replace('\n', '\\n').replace('\t', '\\t')


def set_key(var, apply=False, prompt=None, runner=None, conf_path=None, log=print):
    """One single-variable record into the database, typed at a hidden prompt (never a file, an argv, an echo or
    the shell history): epdb_auth_tool --update-record, else --add-record, the value on stdin only. Dry run unless
    apply. Returns 0 / 1 (as OSA's osa_news keys.set_key)."""
    found = [(record, n) for fields in GROUPS.values() for v, n, record in fields if v == var]
    if not found:
        log('ERROR - %s is not an OCA key (keys.GROUPS)' % var)
        return 1
    record, n = found[0]
    if sum(1 for fields in GROUPS.values() for _, _, r in fields if r == record) > 1:
        log('ERROR - %s holds more than one variable: set it with epdb_auth_tool on the workstation' % record)
        return 1
    c = conf(conf_path)
    if c.get('DRSECRETS_KEY_SOURCE', 'master') != 'master' or not c.get('DRSECRETS_MASTER_KEY'):
        log('ERROR - writing needs the database\'s master key (DRSECRETS_KEY_SOURCE=master in drsecrets.conf): '
            'run it on the workstation')
        return 1
    import getpass
    value = (prompt or getpass.getpass)('%s (not shown): ' % var).strip()
    if not value:
        log('ERROR - nothing typed: nothing changed')
        return 1
    run = runner or (lambda argv, data: _run(argv, data, 120))
    base = [c['EPDB_AUTH_TOOL'], '--key=%s' % c['DRSECRETS_MASTER_KEY'], '--non-interactive']
    dry = [] if apply else ['--dry-run']
    data = '%s=%s\n' % (FIELD_NAMES[n], _escape(value))
    value = None
    res = run(base + dry + ['--update-record=%s' % record, '--record-fd=0', c['DRSECRETS_DB']], data)
    how = 'updated'
    if res.returncode != 0:
        res = run(base + dry + ['--add-record=%s' % record, '--record-fd=0', c['DRSECRETS_DB']],
                  'title=%s\n' % record + data)
        how = 'added'
    data = None
    if res.returncode != 0:
        text = (res.stdout or '').strip().splitlines()
        log('ERROR - %s: epdb_auth_tool exit %s: %s' % (record, res.returncode, text[-1] if text else ''))
        return 1
    log('%s%s: %s' % ('' if apply else 'DRY RUN - would be ', how, record))
    if not apply:
        log('Dry run: nothing changed. Run again with --apply, then `automate/drsecrets.sh check`.')
    return 0


def main(argv=None):
    import argparse
    p = argparse.ArgumentParser(prog='python3 -m oca_apis.keys')
    sub = p.add_subparsers(dest='cmd', required=True)
    sub.add_parser('status')
    s = sub.add_parser('set')
    s.add_argument('var')
    s.add_argument('--apply', action='store_true')
    args = p.parse_args(argv)
    if args.cmd == 'set':
        return set_key(args.var, apply=args.apply)
    rows, err = status()
    print('%-15s %-26s %-26s %-9s %s' % ('group', 'variable', 'record', 'database', 'environment'))
    for r in rows:
        print('%-15s %-26s %-26s %-9s %s' % r)
    if err:
        print('database not readable here: %s' % err)
    return 0


if __name__ == '__main__':
    sys.exit(main())
