#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
hold_parity.py: oca_prod's C++ TAM / FAM (cpp/bin/oca_hold tam|fam --replay) against oca_public's oca_tam / oca_fam on the same recorded
market, run after run: the data files (top 10 and candidates CSV, the plan book, the summary, the archive copies,
the daily-bar cache, the watch list files) and the pages (top 10, public copy, archive, watch lists, css) byte for byte.

  hold_parity.py --public <oca_public python/ folder> --dir OUT [--record] [--runs '-26,-2,0'] [--model tam|fam] [--fake] [--no-pages]

--record runs the Python model live (public data, no keys) at each run time (hours from now, given by --runs) and saves
every market answer it got under OUT/market (index.json + files). Then both sides replay the runs in order on their
own data folders (OUT/py, OUT/cpp). A watch list (profiles/opencrypto/watchlists/test.txt) is made too. Writes only
under OUT. Exit 0 = equal.
"""

import argparse
import datetime
import filecmp
import json
import os
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--record', action='store_true')
ap.add_argument('--runs', default='-26,-2,0')
ap.add_argument('--model', default='tam', choices=['tam', 'fam'])
ap.add_argument('--fake', action='store_true', help="oca_public's synthetic hold market (tests/hold_fakes.py) instead of the live one; runs are hours after its NOW")
ap.add_argument('--no-pages', action='store_true', help='skip the .html pages and the stylesheet')
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_hold'))
a = ap.parse_args()
os.environ['OCA_PUBLIC_FRAGMENTS'] = 'off' if a.no_pages else 'on'
sys.path.insert(0, a.public)
import pandas as pd  # noqa: E402
from oca_cip import market as cip_market  # noqa: E402
from oca_cip.marketdata import Provider  # noqa: E402
from oca_hold import run as hold_run  # noqa: E402
from oca_tam.model import TamModel  # noqa: E402
from oca_fam.model import FamModel  # noqa: E402
Model = FamModel if a.model == 'fam' else TamModel

UTC = datetime.timezone.utc
M = os.path.join(a.dir, 'market')
index_path = os.path.join(M, 'index.json')


def dump(name, rows):
    os.makedirs(M, exist_ok=True)
    with open(os.path.join(M, name), 'w') as f:
        for r in rows:
            f.write(json.dumps(r, allow_nan=True) + '\n')


class Recorder:
    def __init__(self, live):
        self.index = json.load(open(index_path)) if os.path.exists(index_path) else {}
        self.live = live

    def save(self):
        json.dump(self.index, open(index_path, 'w'), indent=1)

    def rows(self, key, fetch):
        if self.live:
            rows = fetch()
            name = 'a%05d.jsonl' % len(os.listdir(M))
            dump(name, rows)
            self.index[key] = name
            return rows
        if key not in self.index:
            raise RuntimeError(key + ': every source failed (not recorded)')
        return [json.loads(x) for x in open(os.path.join(M, self.index[key])) if x.strip()]


def fake_provider_at(now, rec):
    from oca_hold.tests import hold_fakes as HF

    class Fake:
        def __init__(self):
            self.real = HF.HoldMarket(now=pd.Timestamp(now).tz_convert('America/New_York'))

        def snapshot(self):
            return pd.DataFrame(rec.rows('products|%d' % now.timestamp(), lambda: self.real.snapshot().to_dict('records')))

        def candles(self, product_id, granularity='ONE_HOUR', hours=24):
            def fetch():
                df = self.real.candles(product_id, granularity, hours)
                out = []
                for r in df.to_dict('records'):
                    r['start'] = pd.Timestamp(r['start']).strftime('%Y-%m-%dT%H:%M:%SZ')
                    out.append({k: (float(v) if k in ('open', 'high', 'low', 'close', 'volume') else v) for k, v in r.items()})
                return out
            rows = rec.rows('candles|%s|%s|%d' % (product_id, granularity.upper(), hours), fetch)
            if not rows:
                raise RuntimeError('%s candles: no data' % product_id)
            df = pd.DataFrame(rows)
            df['start'] = pd.to_datetime(df['start'], utc=True)
            return df

        def coin_info(self, top=250):
            raise RuntimeError('CoinGecko unavailable')
    prov = Provider(market=Fake())
    prov.fear_greed = lambda: {'date': '2026-10-23', 'value': 64, 'label': 'Greed'}
    return prov


def provider_at(now, rec):
    if a.fake:
        return fake_provider_at(now, rec)
    from oca_apis.providers import registry
    from oca_market import bars
    reg = registry.MarketData() if rec.live else None

    class Reg:
        def products(self, quote='USD', order=None):
            return rec.rows('products', lambda: reg.products(quote, order=order))

        def candles(self, product_id, granularity, start, end, order=None):
            hours = int(round((end - start).total_seconds() / 3600))
            key = 'candles|%s|%s|%d' % (product_id, granularity.upper(), hours)
            return rec.rows(key, lambda: reg.candles(product_id, granularity, start, end))

        def book(self, *x, **k):
            raise RuntimeError('no book')

        def provider(self, name):
            class CG:
                def markets(self, top=250):
                    return rec.rows('coin_info|%d' % top, lambda: reg.provider('coingecko').markets(top=top))
            return CG()

    class Store:
        def __init__(self):
            self.real = bars.BarStore(reg, now=lambda: now) if rec.live else None

        def save_products(self, rows):
            return None

        def candles(self, product_id, granularity, start, end):
            hours = int(round((end - start).total_seconds() / 3600))
            key = 'candles|%s|%s|%d' % (product_id, granularity.upper(), hours)
            return rec.rows(key, lambda: self.real.candles(product_id, granularity, start, end))
    md = cip_market.MarketData(market=Reg(), store=Store(), now=lambda: now)
    prov = Provider(market=md)

    def fg():
        if rec.live:
            from oca_market import sentiment
            try:
                df = sentiment.fear_greed(days=1)
                v = None if df.empty else {k: (x.item() if hasattr(x, 'item') else x) for k, x in df.iloc[0].to_dict().items()}
            except Exception:  # noqa: BLE001
                v = None
            open(os.path.join(M, 'fear_greed.json'), 'w').write(json.dumps(v) + '\n')
            rec.index['fear_greed'] = 'fear_greed.json'
            return v
        p = os.path.join(M, 'fear_greed.json')
        return json.loads(open(p).read()) if os.path.exists(p) else None
    prov.fear_greed = fg
    return prov


def setup_root(root):
    shutil.rmtree(root, ignore_errors=True)
    wl = os.path.join(root, 'profiles', 'opencrypto', 'watchlists')
    os.makedirs(wl)
    open(os.path.join(wl, 'test.txt'), 'w').write('# NAME:Test list\n# PROC:YES\nBTC, eth SOL-USD\nDOGE  # a comment\nnot-a-coin!\n')


hours = [float(x) for x in a.runs.split(',')]
if a.record:
    base = datetime.datetime(2026, 10, 23, 18, 0, tzinfo=UTC) if a.fake else datetime.datetime.now(UTC).replace(microsecond=0)
    shutil.rmtree(M, ignore_errors=True)
    os.makedirs(M)
    times = [base + datetime.timedelta(hours=h) for h in hours]
    json.dump([int(t.timestamp()) for t in times], open(os.path.join(M, 'times.json'), 'w'))
    rec = Recorder(True)
    if a.fake:
        open(os.path.join(M, 'fear_greed.json'), 'w').write(json.dumps({'date': '2026-10-23', 'value': 64, 'label': 'Greed'}) + '\n')
        rec.index['fear_greed'] = 'fear_greed.json'
    setup_root(os.path.join(a.dir, 'record_root'))
    for t in times:
        hold_run.run(Model(), __import__('pathlib').Path(os.path.join(a.dir, 'record_root')), provider_at(t, rec),
                     now=pd.Timestamp(t).tz_convert('America/New_York'))
        rec.save()
times = json.load(open(os.path.join(M, 'times.json')))
py_root, c_root = os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp')
setup_root(py_root)
setup_root(c_root)
bad = same = 0
for i, ts in enumerate(times):
    t = datetime.datetime.fromtimestamp(ts, UTC)
    hold_run.run(Model(), __import__('pathlib').Path(py_root), provider_at(t, Recorder(False)),
                 now=pd.Timestamp(t).tz_convert('America/New_York'))
    got = subprocess.run([a.bin, a.model, '--replay', M, '--now', str(ts), '--data-dir', c_root], capture_output=True, text=True)
    print('run %d at %s: %s' % (i + 1, t.isoformat(), got.stdout.strip() or got.stderr.strip()[-300:]))
    for base, _, files in os.walk(py_root):
        for f in sorted(files):
            if f.endswith('.log') or f.endswith('.lock') or (a.no_pages and (f.endswith('.html') or f.endswith('.css'))):
                continue
            pa = os.path.join(base, f)
            rel = os.path.relpath(pa, py_root)
            if rel.startswith('logs'):
                continue
            pb = os.path.join(c_root, rel)
            if not os.path.exists(pb):
                print('   missing in C++:', rel)
                bad += 1
            elif not filecmp.cmp(pa, pb, shallow=False):
                bad += 1
                la, lb = open(pa).read().splitlines(), open(pb).read().splitlines()
                for k in range(max(len(la), len(lb))):
                    x = la[k] if k < len(la) else '<none>'
                    y = lb[k] if k < len(lb) else '<none>'
                    if x != y:
                        c = next((j for j in range(min(len(x), len(y))) if x[j] != y[j]), min(len(x), len(y)))
                        c = max(0, c - 120)
                        print('   differs: %s line %d col %d\n     python: %s\n     c++:    %s' % (rel, k + 1, c, x[c:c + 400], y[c:c + 400]))
                        break
            else:
                same += 1
    for base, _, files in os.walk(c_root):      # files only the C++ side wrote
        for f in sorted(files):
            rel = os.path.relpath(os.path.join(base, f), c_root)
            if rel.startswith('logs') or f.endswith('.log') or f.endswith('.lock'):
                continue
            if not os.path.exists(os.path.join(py_root, rel)):
                print('   only in C++:', rel)
                bad += 1
    if bad:
        break
print('hold parity: %d file checks equal, %d differ or missing' % (same, bad))
sys.exit(1 if bad else 0)
