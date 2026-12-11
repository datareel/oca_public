#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
news_parity.py: oca_prod's C++ crypto news stack (cpp/bin/oca_news_fetch --replay) against oca_public's
python/oca_apis/news on the same recorded answers: every NEWS_ITEM row byte for byte and each provider's status
(ok, items; the error texts and timings are left out).

  news_parity.py --public <oca_public python/ folder> --dir SCRATCH [--record]

--record reads the free providers live once (the keyed ones are not recorded: their URLs carry the key) and saves
every answer under SCRATCH/news (index.json + files). Writes only under SCRATCH. Exit 0 = equal.
"""

import argparse
import json
import os
os.environ['OCA_KEYS_DB'] = '/nonexistent/oca_keys.ehd'   # never the person's own keys store (oca_keys)
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--record', action='store_true')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_news_fetch'))
a = ap.parse_args()
sys.path.insert(0, a.public)
from oca_apis.news import providers, registry  # noqa: E402

D = os.path.join(a.dir, 'news')
idx_path = os.path.join(D, 'index.json')
FREE = [n for n in providers.NAMES if n not in ('cryptopanic', 'cryptocompare')]
if a.record:
    os.makedirs(D, exist_ok=True)
    index = {}

    def rec(url, headers=None, timeout=20, opener=None):
        body = providers.fetch(url, headers, timeout, opener)
        name = 'a%03d.body' % len(index)
        open(os.path.join(D, name), 'wb').write(body)
        index[url] = name
        return body
    registry.NewsData({'news_api': FREE}, get=rec).fetch()
    json.dump(index, open(idx_path, 'w'), indent=1)
index = json.load(open(idx_path))


def replay(url, headers=None, timeout=20, opener=None):
    if url not in index:
        raise RuntimeError('not recorded')
    return open(os.path.join(D, index[url]), 'rb').read()


env = dict(os.environ)
for k in list(env):
    if k.startswith('CRYPTOPANIC') or k.startswith('CRYPTOCOMPARE'):
        env.pop(k)
for k in list(os.environ):
    if k.startswith('CRYPTOPANIC') or k.startswith('CRYPTOCOMPARE'):
        os.environ.pop(k)
items, status = registry.NewsData({}, get=replay).fetch()
py_lines = [json.dumps(r) for r in items]
st_path = os.path.join(a.dir, 'c_status.json')
got = subprocess.run([a.bin, '--replay', D, '--status', st_path], capture_output=True, text=True, env=env)
c_lines = got.stdout.splitlines()
bad = 0
if py_lines != c_lines:
    bad += 1
    for k in range(max(len(py_lines), len(c_lines))):
        x = py_lines[k] if k < len(py_lines) else '<none>'
        y = c_lines[k] if k < len(c_lines) else '<none>'
        if x != y:
            print('item %d differs\n  python: %s\n  c++:    %s' % (k + 1, x[:400], y[:400]))
            break
else:
    print('items: %d equal' % len(py_lines))
cst = json.load(open(st_path))
for p, c in zip(status, cst):
    keep = ('name', 'kind', 'ok', 'items')
    pp, cc = {k: p[k] for k in keep}, {k: c[k] for k in keep}
    if pp != cc or (p['error'].startswith('not configured') != c['error'].startswith('not configured')):
        bad += 1
        print('status differs\n  python: %s\n  c++:    %s' % (p, c))
print('status: ' + ', '.join('%s %s' % (s['name'], s['items'] if s['ok'] else 'not configured' if s['error'].startswith('not configured')
                                        else 'error') for s in status))

# the keyed providers on made-up answers (a dummy key; nothing goes to the network)
import urllib.parse  # noqa: E402
KEY = 'dummy-test-key'
cp_url = providers.CryptoPanic.URL + '?' + urllib.parse.urlencode({'auth_token': KEY, 'public': 'true'})
cp = {'results': [
    {'id': 101, 'title': '  Bitcoin ETF flows turn positive\u00a0', 'published_at': '2026-11-18T21:04:05Z',
     'original_url': 'https://example.com/a', 'instruments': [{'code': 'btc'}, {'code': ''}]},
    {'id': 102, 'title': 'Solana outage report', 'published_at': '2026-11-18T19:00:00.123+00:00', 'url': 'https://cp.example/b',
     'currencies': [{'code': 'sol'}]},
    {'id': 103, 'title': 'No date', 'published_at': None, 'url': 'https://cp.example/c'}]}
cc = {'Data': [
    {'id': '9001', 'title': 'ETH staking update', 'published_on': 1795060000, 'url': 'https://example.com/e',
     'categories': 'ETH|Regulation|BTC|TOOLONGCATEGORYNAME| |X-Y'},
    {'id': 9002, 'title': 'No time', 'published_on': 0, 'url': 'https://example.com/f', 'categories': ''}]}
KD = os.path.join(a.dir, 'keyed')
os.makedirs(KD, exist_ok=True)
open(os.path.join(KD, 'cp.json'), 'w').write(json.dumps(cp))
open(os.path.join(KD, 'cc.json'), 'w').write(json.dumps(cc))
json.dump({cp_url: 'cp.json', providers.CryptoCompare.URL: 'cc.json'}, open(os.path.join(KD, 'index.json'), 'w'))
kidx = json.load(open(os.path.join(KD, 'index.json')))
os.environ.update(CRYPTOPANIC_API_KEY=KEY, CRYPTOCOMPARE_API_KEY=KEY)
items, status = registry.NewsData({'news_api': ['cryptopanic', 'cryptocompare']},
                                  get=lambda url, headers=None, **k: open(os.path.join(KD, kidx[url]), 'rb').read()).fetch()
got = subprocess.run([a.bin, '--replay', KD, '--names', 'cryptopanic,cryptocompare'], capture_output=True, text=True,
                     env=dict(env, CRYPTOPANIC_API_KEY=KEY, CRYPTOCOMPARE_API_KEY=KEY))
py_k = [json.dumps(r) for r in items]
if py_k != got.stdout.splitlines():
    bad += 1
    print('keyed providers differ\n  python: %s\n  c++:    %s' % (py_k, got.stdout.splitlines() or got.stderr))
else:
    print('keyed providers: %d items equal' % len(py_k))

# ---- oca_news on the recorded headlines: the store, the hot list, the learning cases, the DB feeds ----
import contextlib  # noqa: E402
import datetime  # noqa: E402
import functools  # noqa: E402
import io  # noqa: E402
import re  # noqa: E402
import shutil  # noqa: E402
from oca_news import cli as ncli, learn as nlearn, store as nstore  # noqa: E402
from oca_db import jsonl  # noqa: E402
from oca_db.feeds import news as nfeed  # noqa: E402
NOW = 1795063800    # 2026-11-19 00:30 ET
PRODUCTS = [{'product_id': p + '-USD', 'symbol': p, 'name': n, 'change_24h_pct': ch} for p, n, ch in (
    ('BTC', 'Bitcoin', 3.2), ('ETH', 'Ethereum', -16.5), ('SOL', 'Solana', 22.0), ('XRP', 'XRP', 15.0), ('DOGE', 'Dogecoin', None),
    ('NEAR', 'NEAR Protocol', 18.1), ('LINK', 'Chainlink', -40.0), ('SHIB', 'Shiba Inu', 1.0), ('ICP', 'Internet Computer', 30.5),
    ('OP', 'Optimism', 2.0), ('SUI', 'Sui', 16.0), ('ADA', 'Cardano', float('nan')), ('USDC', 'USD Coin', 0.0),
    ('AAVE', 'Aave', 12.0), ('UNI', 'Uniswap', -15.0), ('HYPE', 'Hyperliquid', 25.0), ('ZEC', 'Zcash', 19.0))]
PJ = os.path.join(a.dir, 'products.jsonl')
open(PJ, 'w').write(''.join(json.dumps(r, allow_nan=True) + '\n' for r in PRODUCTS))
PYR, CPR = os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp')
for r in (PYR, CPR):
    shutil.rmtree(r, ignore_errors=True)
    os.makedirs(r)
os.environ.update(OCA_DATA=PYR, OCAdata=PYR, OCA_NODE='testnode')
for k in ('CRYPTOPANIC_API_KEY', 'CRYPTOCOMPARE_API_KEY'):
    os.environ.pop(k, None)
for k in ('OCAvar', 'OCAscreeners'):
    os.environ.pop(k, None)
    env.pop(k, None)
env.update(OCA_DATA=CPR, OCAdata=CPR, OCA_NODE='testnode')
UTC = datetime.timezone.utc
now_dt = datetime.datetime.fromtimestamp(NOW, UTC)
nstore.add = functools.partial(nstore.add, now=now_dt)
_hot, _cases, _save = nstore.hot, nlearn.cases, nlearn.save
nstore.hot = lambda now=None, hours=24, env=None: _hot(now_dt, hours, env)
nlearn.cases = lambda products, now=None, env=None, move=nlearn.MOVE: _cases(products, now_dt, env, move)
nlearn.save = lambda found, now=None, env=None: _save(found, now_dt, env)


def both(cmd, extra=()):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        ncli.main([cmd], fetch=replay, product_rows=PRODUCTS)
    got = subprocess.run([os.path.join(os.path.dirname(a.bin), 'oca_news'), cmd, '--products', PJ, '--replay', D, '--now', str(NOW)]
                         + list(extra), capture_output=True, text=True, env=env)
    return out.getvalue().replace(PYR, 'ROOT'), (got.stdout + got.stderr).replace(CPR, 'ROOT')


def same(what, x, y):
    global bad
    if x == y:
        print('%s: equal (%d bytes)' % (what, len(x)))
        return
    bad += 1
    xl, yl = x.splitlines(), y.splitlines()
    for k in range(max(len(xl), len(yl))):
        p = xl[k] if k < len(xl) else '<none>'
        q = yl[k] if k < len(yl) else '<none>'
        if p != q:
            print('%s differs at line %d\n  python: %s\n  c++:    %s' % (what, k + 1, p[:300], q[:300]))
            return


def tree(root, sub):
    out = {}
    base = os.path.join(root, sub)
    for d, _, files in os.walk(base):
        for f in sorted(files):
            if f == 'sources_status.json':
                continue
            out[os.path.relpath(os.path.join(d, f), base)] = re.sub(r'"time_us": \d+', '"time_us": T', open(os.path.join(d, f)).read())
    return out


for cmd in ('fetch', 'fetch', 'hot', 'learn', 'learn'):     # a second fetch / learn adds nothing new
    p_out, c_out = both(cmd)
    same('oca_news %s output' % cmd, p_out, c_out)
pt, ct = tree(PYR, 'var/oca_news'), tree(CPR, 'var/oca_news')
for k in sorted(set(pt) | set(ct)):
    same('store ' + k, pt.get(k, '<missing>'), ct.get(k, '<missing>'))
os.environ.update(OCA_DATA=PYR, OCAdata=PYR)
from oca_common import clock as oclock  # noqa: E402
today = oclock.oca_day(now_dt)
days = sorted({k[:10] for k in pt if re.match(r'\d{4}-\d\d-\d\d\.jsonl$', k)} | {today.isoformat()})
for day in days:
    d = datetime.date.fromisoformat(day)
    items = nstore.read_day(d)
    hot = _hot(now_dt) if d == today else None
    jsonl.append('news', d, nfeed.news_objects(d, items, hot, now_dt, node='testnode'))
    lp = os.path.join(nstore.folder(), 'learn', '%s.jsonl' % day)
    cs = [json.loads(x) for x in open(lp) if x.strip()] if os.path.exists(lp) else []
    jsonl.append('news_learn', d, nfeed.learn_objects(d, cs, now_dt, node='testnode'))
    subprocess.run([os.path.join(os.path.dirname(a.bin), 'oca_news'), 'feed', '--day', day, '--now', str(NOW)], capture_output=True, env=env)
for sub in ('var/oca_db/news', 'var/oca_db/news_learn'):
    pt, ct = tree(PYR, sub), tree(CPR, sub)
    for k in sorted(set(pt) | set(ct)):
        same(sub + '/' + k, pt.get(k, '<missing>'), ct.get(k, '<missing>'))
print('news parity: %d differ' % bad)
sys.exit(1 if bad else 0)
