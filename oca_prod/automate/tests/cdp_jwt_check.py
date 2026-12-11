#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
cdp_jwt_check.py: cpp/bin/cdp_jwt_test's Coinbase request JWT (cpp/oca_apis/cdp_auth.h) against PyJWT, with
throw-away keys made here (never a real key): an EC P-256 PEM key (ES256), an Ed25519 key as bare base64 (EdDSA),
the same in PEM lines, and the refusals (a plain key file is never read: keys come from the environment only, half
of the environment pair, no key, not a key). Writes only under --dir. Exit 0 = all good.

  cdp_jwt_check.py --dir OUT [--bin cpp/bin/cdp_jwt_test]
"""

import argparse
import base64
import re
import json
import os
os.environ['OCA_KEYS_DB'] = '/nonexistent/oca_keys.ehd'   # never the person's own keys store (oca_keys)
import shutil
import subprocess
import sys
import time

import jwt
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec, ed25519

ap = argparse.ArgumentParser()
ap.add_argument('--dir', required=True)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/cdp_jwt_test'))
a = ap.parse_args()
shutil.rmtree(a.dir, ignore_errors=True)
os.makedirs(a.dir)
URI = 'GET api.coinbase.com/api/v3/brokerage/key_permissions'
NAME = 'organizations/test-org/apiKeys/test-key'
bad = 0


def run(env_extra, *args):
    env = {k: v for k, v in os.environ.items() if not k.startswith('COINBASE_') and k != 'OCA_COINBASE_TRADE_KEY_FILE'}
    env['HOME'] = a.dir          # the default key file paths resolve under the scratch folder
    env.update(env_extra)
    return subprocess.run([a.bin, URI, *args], capture_output=True, text=True, env=env)


def check(label, env_extra, public_key, alg):
    global bad
    now = int(time.time())
    got = run(env_extra, str(now))
    if got.returncode:
        print('FAIL %s: %s' % (label, got.stderr.strip()))
        bad += 1
        return
    token = got.stdout.strip()
    try:
        head = jwt.get_unverified_header(token)
        claims = jwt.decode(token, public_key, algorithms=[alg], options={'verify_aud': False})
        assert head['alg'] == alg and head['kid'] == NAME and head['typ'] == 'JWT' and len(head['nonce']) == 64, head
        assert claims == {'sub': NAME, 'iss': 'cdp', 'nbf': now, 'exp': now + 120, 'uri': URI}, claims
        print('ok   %s' % label)
    except Exception as error:
        print('FAIL %s: %s' % (label, error))
        bad += 1


def refused(label, env_extra, needle):
    global bad
    got = run(env_extra)
    if got.returncode and needle in got.stderr:
        print('ok   %s refused' % label)
    else:
        print('FAIL %s: expected a refusal with %r, got %r' % (label, needle, (got.stdout + got.stderr).strip()))
        bad += 1


ec_key = ec.generate_private_key(ec.SECP256R1())
ec_pem = ec_key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.TraditionalOpenSSL,
                              serialization.NoEncryption()).decode()
check('ES256 PEM in the environment', {'COINBASE_TRADE_API_KEY': NAME, 'COINBASE_TRADE_API_SECRET': ec_pem},
      ec_key.public_key(), 'ES256')
check('ES256 PEM with literal \\n', {'COINBASE_TRADE_API_KEY': NAME, 'COINBASE_TRADE_API_SECRET': ec_pem.replace('\n', '\\n')},
      ec_key.public_key(), 'ES256')
ed_key = ed25519.Ed25519PrivateKey.generate()
raw = ed_key.private_bytes(serialization.Encoding.Raw, serialization.PrivateFormat.Raw, serialization.NoEncryption())
pub = ed_key.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)
b64_64 = base64.b64encode(raw + pub).decode()
check('EdDSA 64 byte base64', {'COINBASE_TRADE_API_KEY': NAME, 'COINBASE_TRADE_API_SECRET': b64_64}, ed_key.public_key(), 'EdDSA')
check('EdDSA 32 byte base64', {'COINBASE_TRADE_API_KEY': NAME, 'COINBASE_TRADE_API_SECRET': base64.b64encode(raw).decode()},
      ed_key.public_key(), 'EdDSA')
check('EdDSA in PEM lines', {'COINBASE_TRADE_API_KEY': NAME,
                             'COINBASE_TRADE_API_SECRET': '-----BEGIN EC PRIVATE KEY-----\n%s\n-----END EC PRIVATE KEY-----\n' % b64_64},
      ed_key.public_key(), 'EdDSA')
# no plain key file is ever read (owner 11/19: keys only from the encrypted database): a CDP portal JSON file next to
# HOME's old default path and named by the old variable is ignored
kf = os.path.join(a.dir, '.config', 'oca', 'coinbase_trade_key.json')
os.makedirs(os.path.dirname(kf))
with open(kf, 'w') as f:
    json.dump({'name': NAME, 'privateKey': ec_pem}, f)
os.chmod(kf, 0o600)
refused('a plain key file', {'OCA_COINBASE_TRADE_KEY_FILE': kf}, 'are not set')
refused('half of the environment pair', {'COINBASE_TRADE_API_KEY': NAME}, 'set both')
refused('no key at all', {}, 'no Coinbase trade key')
refused('not a key', {'COINBASE_TRADE_API_KEY': NAME, 'COINBASE_TRADE_API_SECRET': 'not a key!'}, 'neither PEM nor valid base64')
# the trader's own load (TRADE_KEYS_ACCEPTED in cdp_auth.h): accepted in the private production source, refused in
# the public copy, never anything in between
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/oca_apis/cdp_auth.h')).read()
acc = re.search(r'^const bool TRADE_KEYS_ACCEPTED = (true|false);$', src, re.M)
env = {k: v for k, v in os.environ.items() if not k.startswith('COINBASE_')}
env.update({'COINBASE_TRADE_API_KEY': NAME, 'COINBASE_TRADE_API_SECRET': ec_pem})
p = subprocess.run([a.bin, '--policy'], env=env, capture_output=True, text=True)
if acc and acc.group(1) == 'true' and p.returncode == 0 and p.stdout.strip() == 'accepted':
    print('ok   the trader accepts a trade key (private production source)')
elif acc and acc.group(1) == 'false' and p.returncode != 0 and 'not accepted' in p.stderr:
    print('ok   the trader refuses every trade key (public source)')
else:
    print('FAIL trade key policy: TRADE_KEYS_ACCEPTED %s, got rc %d %r' % (acc.group(1) if acc else '?', p.returncode, (p.stdout + p.stderr).strip()))
    bad += 1
# no owner record check (retired 12/10/2026): the same program run from a tree without OWNER_EXCEPTION_TRADE_KEYS.md
# loads the trade key as the source allows
nb = os.path.join(a.dir, 'norecord', 'cpp', 'bin')
os.makedirs(nb)
shutil.copy2(a.bin, nb)
p = subprocess.run([os.path.join(nb, os.path.basename(a.bin)), '--policy'], env=env, capture_output=True, text=True)
if acc and acc.group(1) == 'true':
    ok_nr = p.returncode == 0 and p.stdout.strip() == 'accepted'
else:
    ok_nr = p.returncode != 0 and 'not accepted' in p.stderr
if ok_nr:
    print('ok   no record file needed: the trade key policy is the same from any source tree')
else:
    print('FAIL from a tree with no record file: got rc %d %r' % (p.returncode, (p.stdout + p.stderr).strip()))
    bad += 1
print('cdp jwt check: %s' % ('all good' if not bad else '%d failed' % bad))
sys.exit(1 if bad else 0)
