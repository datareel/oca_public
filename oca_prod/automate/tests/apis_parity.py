#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
apis_parity.py: oca_prod's C++ providers against oca_public's Python providers, byte for byte.

  apis_parity.py --public <oca_public python/ folder> --out DIR [--record]

--record asks the real vendors once (public endpoints, no keys) through oca_public's providers and saves every
answer under DIR (index.json: request -> answer file, plan.json: the calls made, expected.jsonl: the Python
records). Without --record the saved answers are used again. Then cpp/bin/oca_apis_test --replay DIR must print
expected.jsonl exactly. Exit 0 = byte-equal. Writes only under DIR.
"""

import argparse
import datetime
import json
import os
import subprocess
import sys
import urllib.parse
import urllib.request

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--out', required=True)
ap.add_argument('--record', action='store_true')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_apis_test'))
a = ap.parse_args()
sys.path.insert(0, a.public)
from oca_apis import http, records  # noqa: E402
from oca_apis.providers.coinbase import Coinbase  # noqa: E402
from oca_apis.providers.kraken import Kraken  # noqa: E402
from oca_apis.providers.coingecko import CoinGecko  # noqa: E402

os.makedirs(a.out, exist_ok=True)
index_path = os.path.join(a.out, 'index.json')
index = {} if a.record else json.load(open(index_path))
plan_path = os.path.join(a.out, 'plan.json')

UTC = datetime.timezone.utc
if a.record:
    now = int(datetime.datetime.now(UTC).timestamp())
    day_end = now - now % 86400
    plan = {'now': now, 'steps': [
        {'provider': 'coinbase', 'call': 'products', 'quote': 'USD'},
        {'provider': 'coinbase', 'call': 'candles', 'product_id': 'BTC-USD', 'granularity': 'ONE_HOUR',
         'start': day_end - 3 * 86400, 'end': day_end},
        {'provider': 'coinbase', 'call': 'candles', 'product_id': 'ETH-USD', 'granularity': 'ONE_MINUTE',
         'start': day_end - 7 * 3600, 'end': day_end},
        {'provider': 'coinbase', 'call': 'book', 'product_id': 'BTC-USD', 'limit': 250},
        {'provider': 'coinbase', 'call': 'ticker', 'product_ids': ['BTC-USD', 'SOL-USD']},
        {'provider': 'kraken', 'call': 'candles', 'product_id': 'BTC-USD', 'granularity': 'ONE_HOUR',
         'start': day_end - 86400, 'end': day_end},
        {'provider': 'kraken', 'call': 'candles', 'product_id': 'ETH-USD', 'granularity': 'SIX_HOUR',
         'start': day_end - 2 * 86400, 'end': day_end},
        {'provider': 'kraken', 'call': 'book', 'product_id': 'ETH-USD', 'limit': 100},
        {'provider': 'kraken', 'call': 'ticker', 'product_ids': ['BTC-USD', 'ETH-USD', 'DOGE-USD']},
        {'provider': 'coingecko', 'call': 'markets', 'top': 50},
    ]}
    json.dump(plan, open(plan_path, 'w'), indent=1)
else:
    plan = json.load(open(plan_path))


def recording_get(url, params=None, headers=None):
    key = url + ('?' + urllib.parse.urlencode(params) if params else '')
    if a.record:
        full = key
        req = urllib.request.Request(full, headers={'User-Agent': http.USER_AGENT, 'Accept': 'application/json'})
        body = urllib.request.urlopen(req, timeout=30).read().decode('utf-8')
        name = 'a%04d.json' % len(index)
        open(os.path.join(a.out, name), 'w').write(body)
        index[key] = name
        return json.loads(body)
    return json.loads(open(os.path.join(a.out, index[key])).read())


now = plan['now']
clock = lambda: datetime.datetime.fromtimestamp(now, UTC)  # noqa: E731
P = {'coinbase': Coinbase(get=recording_get, now=clock), 'kraken': Kraken(get=recording_get, now=clock),
     'coingecko': CoinGecko(get=recording_get, now=clock, key='')}
lines = []
for s in plan['steps']:
    p = P[s['provider']]
    c = s['call']
    if c == 'products':
        rows = p.products(s.get('quote', 'USD'))
    elif c == 'candles':
        rows = p.candles(s['product_id'], s['granularity'], datetime.datetime.fromtimestamp(s['start'], UTC),
                         datetime.datetime.fromtimestamp(s['end'], UTC))
    elif c == 'book':
        rows = [p.book(s['product_id'], s.get('limit', 250))]
    elif c == 'ticker':
        rows = p.ticker(s['product_ids'])
    else:
        rows = p.markets(s.get('top', 250))
    lines += [json.dumps(r, allow_nan=True) for r in rows]
if a.record:
    json.dump(index, open(index_path, 'w'), indent=1)
expected = '\n'.join(lines) + '\n'
open(os.path.join(a.out, 'expected.jsonl'), 'w').write(expected)
got = subprocess.run([a.bin, '--replay', a.out], capture_output=True, text=True)
open(os.path.join(a.out, 'got.jsonl'), 'w').write(got.stdout)
if got.returncode != 0:
    print('oca_apis_test failed:', got.stderr.strip())
    sys.exit(1)
if got.stdout == expected:
    print('apis parity: %d records byte-equal (%d vendor answers)' % (len(lines), len(index)))
    sys.exit(0)
gl, el = got.stdout.splitlines(), expected.splitlines()
for i, (x, y) in enumerate(zip(gl, el)):
    if x != y:
        print('first difference, record %d:\n  python: %s\n  c++:    %s' % (i + 1, y[:400], x[:400]))
        break
else:
    print('record counts differ: python %d, c++ %d' % (len(el), len(gl)))
sys.exit(1)
