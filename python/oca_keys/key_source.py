# Copyright (c) 2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.

"""Where OCA's keys come from (port of oca_prod cpp/oca_keys/key_source), in order:

    1. the environment (a secrets loader the node runs, or a person's `read -rs`);
    2. OCA's encrypted key store (keystore.py), opened once a process and unlocked by OCA_KEYS_KEY_FILE,
       OCA_KEYS_RSA=1 (OCA_KEYS_RSA_PASSPHRASE_FILE), OCA_KEYS_SMARTCARD=1 (the PIN at a
       terminal), else the saved KMS / vault / command settings, else the password asked at a terminal.

Never a plain text key file. secret() never returns a trading key (is_live_key_name); only broker code reads one
through live_key() (oca_prod's cdp_auth.h; this Python version trades virtually and reads none). Records:
COINBASE_API_KEY / COINBASE_API_SECRET = coinbase username / password, COINBASE_TRADE_API_KEY /
COINBASE_TRADE_API_SECRET = coinbase-trade username / password; any other NAME = NAME in lower case without _API_KEY / _KEY /
_TOKEN (ANTHROPIC_API_KEY -> anthropic), its password field.
"""
import getpass
import os
import sys
import threading

from . import unlock
from .keystore import Auth, KeyStore, valid_name

_LIVE_WORDS = ('LIVE', 'TRADE', 'TRADING', 'BROKER')

_lock = threading.Lock()
_state = {'tried': False, 'prompt': False, 'error': '', 'ks': None, 'values': {}}


def is_live_key_name(env_name):
    """True when an environment variable name marks a live or trading account's key: OCA never accepts one."""
    u = (env_name or '').upper()
    return any(w in u for w in _LIVE_WORDS)


def default_keys_db():
    return os.environ.get('OCA_KEYS_DB') or os.path.join(os.path.expanduser('~'), '.config', 'oca', 'keys', 'oca_keys.ehd')


def record_for(env_name):
    """(record, field) or None"""
    if env_name == 'COINBASE_API_KEY':
        return 'coinbase', 'username'
    if env_name == 'COINBASE_API_SECRET':
        return 'coinbase', 'password'
    if env_name in ('COINBASE_TRADE_API_KEY', 'COINBASE_TRADE_API_SECRET'):
        return 'coinbase-trade', 'username' if env_name == 'COINBASE_TRADE_API_KEY' else 'password'
    r = env_name.lower()
    for end in ('_api_key', '_key', '_token'):
        if len(r) > len(end) and r.endswith(end):
            r = r[:-len(end)]
            break
    return (r, 'password') if valid_name(r) else None


def _ask(prompt):
    if not _state['prompt'] or not sys.stdin.isatty():
        return ''
    try:
        return getpass.getpass(prompt)
    except (EOFError, KeyboardInterrupt):
        return ''


def _open():
    s = _state
    if s['tried']:
        return s['ks'] is not None
    s['tried'] = True
    db = default_keys_db()
    if not os.path.exists(db):
        s['error'] = 'no keys database at %s (make one with: oca_keys init)' % db
        return False
    folder = os.path.dirname(db)
    auth = Auth()
    e = os.environ
    if e.get('OCA_KEYS_PASSWORD_FILE'):
        # owner 12/10/2026: no password in a plain file (a KMS, vault or command unlock keeps none on disk)
        s['error'] = ('OCA_KEYS_PASSWORD_FILE is not supported: no password file (OCA keeps no password in a plain file; '
                      'use a KMS / vault / command unlock, a key file, RSA or a smart card)')
        return False
    if e.get('OCA_KEYS_KEY_FILE'):
        auth.method, auth.file = 'key_file', e['OCA_KEYS_KEY_FILE']
    elif e.get('OCA_KEYS_RSA') == '1':
        auth.method, auth.rsa_passphrase_file = 'rsa', e.get('OCA_KEYS_RSA_PASSPHRASE_FILE', '')
    elif e.get('OCA_KEYS_SMARTCARD') == '1':
        pin = _ask('smart card PIN: ')
        if not pin:
            s['error'] = 'OCA_KEYS_SMARTCARD=1 needs a person at a terminal for the PIN'
            return False
        auth = Auth(method='smartcard', smartcard_slot=e.get('OCA_KEYS_SMARTCARD_SLOT', ''),
                    smartcard_cert_id=e.get('OCA_KEYS_SMARTCARD_CERT_ID', ''),
                    smartcard_provider=e.get('OCA_KEYS_SMARTCARD_PROVIDER', ''), password=pin)
    else:
        c, err = unlock.load(folder)
        if c:
            pw, err = unlock.fetch(c, folder)
            if not pw:
                s['error'] = c['provider'] + ' unlock: ' + err
                return False
            auth.password = pw
        elif err:
            s['error'] = err
            return False
        else:
            pw = _ask('OCA keys database password: ')
            if not pw:
                s['error'] = ('the keys database %s is locked: no unlock method (OCA_KEYS_KEY_FILE, '
                              'OCA_KEYS_RSA=1, `oca_keys kms setup`, or a person at a terminal)' % db)
                return False
            auth.password = pw
    ks = KeyStore(db, auth)
    if not ks.tool_found():
        s['error'] = 'epdb_auth_tool not found (%s): install EPDB' % ks.tool
        return False
    s['ks'] = ks
    return True


def secret(env_name):
    """(key, why): in memory only; why never holds a value."""
    if not env_name:
        return '', 'no key variable named'
    if is_live_key_name(env_name):
        return '', env_name + ' names a live trading key: only the broker code reads a trading key (live_key)'
    return _lookup(env_name)


def _lookup(env_name):
    k = os.environ.get(env_name, '').rstrip()
    if k:
        return k, ''
    rf = record_for(env_name)
    if not rf:
        return '', 'no key: ' + env_name + ' is not set'
    record, field = rf
    with _lock:
        s = _state
        if env_name not in s['values']:
            v = ''
            if _open():
                r, v = s['ks'].get(record, field)
                if not r.ok and r.code != 3:
                    return '', 'no key: ' + env_name + ' is not set, and the keys database: ' + r.error
            s['values'][env_name] = v.rstrip()
        v = s['values'][env_name]
        if v:
            return v, ''
        where = ('no %s %s there; oca_keys set %s' % (record, field, record)) if s['ks'] else s['error']
        return '', ('no key: ' + env_name + ' is not set (keys come only from the environment or OCA\'s encrypted keys '
                    'database: ' + where + ')')


def live_key(env_name):
    """(key, why): a live broker key, for broker code only (owner 12/10/2026: OCA may accept live keys for the
    user's own account, from the encrypted store or the environment only): the environment, then the store, as
    secret(), without the live name refusal. Reading a key sends no order."""
    if not env_name:
        return '', 'no key variable named'
    return _lookup(env_name)


def allow_password_prompt(allow):
    with _lock:
        _state['prompt'] = bool(allow)


def reset_key_source():
    with _lock:
        _state.update(tried=False, error='', ks=None, values={})
