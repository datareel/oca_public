#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
cone_parity.py: oca_prod's C++ forecast cone (cpp/bin/oca_cone) against oca_public's oca_cone on the same synthetic
market: archived CIP lists (plain and .gz, several per day, one empty, lists across the DST change and after the
flatten) and fat-tailed hourly random walks with BTC regimes. Compared byte for byte: forecast_model.json (fit),
the backtest table, the forecast lines, the Forecast DB feed (run objects) and the scores.

  cone_parity.py --public <oca_public python/ folder> --dir SCRATCH [--days 30] [--seed 7]

Writes only under SCRATCH. Exit 0 = equal.
"""

import argparse
import datetime
import gzip
import json
import math
import os
import random
import shutil
import subprocess
import sys

ap = argparse.ArgumentParser()
ap.add_argument('--public', required=True)
ap.add_argument('--dir', required=True)
ap.add_argument('--days', type=int, default=30)
ap.add_argument('--seed', type=int, default=7)
ap.add_argument('--bin', default=os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../cpp/bin/oca_cone'))
a = ap.parse_args()
os.environ['OCA_PUBLIC_FRAGMENTS'] = 'off'
sys.path.insert(0, a.public)
from oca_common import clock  # noqa: E402
from oca_cone import cli, spec  # noqa: E402
from oca_cone import fit as F  # noqa: E402

UTC = datetime.timezone.utc
shutil.rmtree(a.dir, ignore_errors=True)
BARS, HIST = os.path.join(a.dir, 'bars'), os.path.join(a.dir, 'history')
PY, CP = os.path.join(a.dir, 'py'), os.path.join(a.dir, 'cpp')
REPORTS = os.path.join(a.dir, 'reports')
for d in (BARS, HIST, PY, CP, REPORTS):
    os.makedirs(d)

rng = random.Random(a.seed)
PRODUCTS = ['BTC-USD'] + ['C%d-USD' % i for i in range(12)]
first_day = datetime.date(2026, 10, 15)
start = datetime.datetime.combine(first_day, datetime.time(0), UTC) - datetime.timedelta(days=4)
n_hours = (a.days + 6) * 24
end_bars = start + datetime.timedelta(hours=n_hours)
for p in PRODUCTS:
    vol = 0.004 if p == 'BTC-USD' else rng.choice([0.006, 0.01, 0.015, 0.025])
    price, t = rng.choice([0.05, 1.7, 23.0, 410.0, 61000.0]) if p != 'BTC-USD' else 90000.0, start
    with open(os.path.join(BARS, p + '.jsonl'), 'w') as f:
        for k in range(n_hours):
            day_n = k // 24
            drift = 0.002 * math.sin(day_n / 3.0 + (0 if p == 'BTC-USD' else rng.random()))
            z = rng.gauss(0, 1)
            if rng.random() < 0.08:
                z *= 3.0                                          # fat tails: the bands must widen
            price *= math.exp(drift + vol * z)
            if k % 97 == 13 and p != 'BTC-USD':
                f.write(json.dumps([int(t.timestamp()), 0.0]) + '\n')   # a bad bar: the zero close is left out of sigma
            else:
                f.write(json.dumps([int(t.timestamp()), price]) + '\n')
            t += datetime.timedelta(hours=1)

os.makedirs(os.path.join(BARS, 'ONE_DAY'))
d0 = datetime.datetime.combine(first_day, datetime.time(0), UTC) - datetime.timedelta(days=120)
n_days = 120 + a.days + 30
for p in PRODUCTS:
    vol = 0.02 if p == 'BTC-USD' else rng.choice([0.03, 0.05, 0.08])
    price, t = 90000.0 if p == 'BTC-USD' else rng.choice([0.05, 1.7, 23.0, 410.0]), d0
    with open(os.path.join(BARS, 'ONE_DAY', p + '.jsonl'), 'w') as f:
        for k in range(n_days):
            z = rng.gauss(0, 1) * (2.5 if rng.random() < 0.1 else 1.0)
            price *= math.exp(0.004 * math.sin(k / 9.0) + vol * z)
            f.write(json.dumps([int(t.timestamp()), 0.0 if (k % 151 == 77 and p != 'BTC-USD') else price]) + '\n')
            t += datetime.timedelta(days=1)

HEAD = 'DT_Rank,Trading_Day,Product,Symbol,Name,Day_Trade_Score\n'


def write_list(stamp, day, picks, gz=False, empty=False):
    name = 'cip_daytrade_top10_%s.csv' % stamp + ('.gz' if gz else '')
    text = HEAD if empty else HEAD + ''.join('%d,%s,%s,%s,"%s, Inc",%.1f\n' % (i + 1, day, p, p.split('-')[0], p, 50 + i)
                                             for i, p in enumerate(picks))
    if gz:
        with gzip.open(os.path.join(HIST, name), 'wt') as f:
            f.write(text)
    else:
        open(os.path.join(HIST, name), 'w').write(text)


for d in range(a.days):
    day = first_day + datetime.timedelta(days=d)
    hh = rng.choice([0, 3, 9, 13, 17, 21, 23])
    mm = rng.choice([0, 15, 45]) if hh != 23 else 50
    stamp = '%s_%02d%02d00' % (day.strftime('%Y%m%d'), hh, mm)
    picks = rng.sample(PRODUCTS[1:], rng.randint(6, 10))
    if d % 9 == 4:
        write_list(stamp, day.isoformat(), picks, empty=True)
        stamp = '%s_%02d%02d01' % (day.strftime('%Y%m%d'), hh, mm)
    write_list(stamp, day.isoformat() + ('T00:00:00' if d % 5 == 0 else ''), picks + (['NOPE-USD'] if d == 3 else []),
               gz=d % 3 == 0)
    if d % 4 == 1:   # a later list the same day (ignored) and an after-flatten list for the next day
        write_list('%s_235800' % day.strftime('%Y%m%d'), (day + datetime.timedelta(days=1)).isoformat(), picks[:3])
open(os.path.join(HIST, 'cip_daytrade_top10_notastamp.csv'), 'w').write(HEAD)


def py_bars(market, product, s, e, granularity='ONE_HOUR'):
    path = os.path.join(BARS, 'ONE_DAY' if granularity == 'ONE_DAY' else '', product + '.jsonl')
    if not os.path.exists(path):
        raise RuntimeError('no bars file')
    out = []
    for line in open(path):
        t, c = json.loads(line)
        if s.timestamp() <= t < e.timestamp():
            out.append((float(t), c))
    return out


cli._bars = py_bars
bad = 0


def run_c(args, root):
    env = dict(os.environ, OCA_DATA=root, OCAdata=root, OCA_NODE='testnode')
    for k in ('OCAvar', 'OCAscreeners'):
        env.pop(k, None)
    return subprocess.run([a.bin] + args + ['--bars-dir', BARS], capture_output=True, text=True, env=env)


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


# ---- fit and backtest ----
samples = cli.samples_from(HIST, market=object())
model = F.fit_selected(samples, '2026-11-18')
py_model = json.dumps(model, indent=1, sort_keys=True)
got = run_c(['fit', '--history', HIST, '--fit-date', '2026-11-18'], CP)
if got.returncode:
    print('c++ fit failed:', got.stderr[-500:])
    sys.exit(1)
c_model = open(os.path.join(CP, 'var', 'oca_cone', 'forecast_model.json')).read()
same('forecast_model.json (%d samples)' % len(samples), py_model, c_model)
py_summary = json.dumps({h: {k: v for k, v in hd.items() if k != 'lean'} for h, hd in model['heads'].items()}, indent=1)
same('fit summary', py_summary + '\n', got.stdout)
print('heads:', {h: ('dropped' if 'dropped' in hd else 'kept', hd['inner'], hd['outer']) for h, hd in model['heads'].items()})
got = run_c(['backtest', '--history', HIST], CP)
same('backtest table', json.dumps({'model': 'cip', 'samples': len(samples), 'backtest': F.backtest(samples)}, indent=1) + '\n', got.stdout)

# ---- forecast and the feed (oca_public cli.forecast_list / score_day on the same bars) ----
import re  # noqa: E402
import contextlib  # noqa: E402
import io  # noqa: E402
fday = first_day + datetime.timedelta(days=a.days - 1)
gen = datetime.datetime.combine(fday, datetime.time(14, 37, 11), clock.ET)
picks = rng.sample(PRODUCTS[1:], 8)
open(os.path.join(REPORTS, 'cip_daytrade_top10.csv'), 'w').write(
    HEAD + ''.join('%d,%s,%s,%s,%s,%.1f\n' % (i + 1, fday.isoformat(), p, p[:2], p, 60.0) for i, p in enumerate(picks)))
open(os.path.join(REPORTS, 'cip_market.json'), 'w').write(json.dumps(
    {'Trading_Day': fday.isoformat(), 'Generated': gen.strftime('%Y-%m-%d %H:%M:%S'), 'BTC_Change_24h': -0.0312}))
os.environ.update(OCA_DATA=PY, OCAdata=PY, OCA_NODE='testnode')
for k in ('OCAvar', 'OCAscreeners'):
    os.environ.pop(k, None)
TIME = re.compile(r'"time_us": -?\d+')


def norm(path):   # the Python feed stamps the wall clock (time_us); the C++ takes --now
    return TIME.sub('"time_us": T', open(path).read())


out = io.StringIO()
with contextlib.redirect_stdout(out):
    cli.forecast_list(object(), model, REPORTS)
got = run_c(['forecast', '--reports', REPORTS, '--now', str(int(gen.timestamp()))], CP)
same('forecast lines', out.getvalue().replace(PY, 'ROOT'), got.stdout.replace(CP, 'ROOT'))
feed_rel = os.path.join('var', 'oca_db', 'forecast', fday.isoformat() + '.jsonl')
same('forecast feed', norm(os.path.join(PY, feed_rel)), norm(os.path.join(CP, feed_rel)))

# ---- scores 13 hours later (1h, 4h, 12h are due; the flatten is not), then after the flatten ----
for later in (gen + datetime.timedelta(hours=13), gen + datetime.timedelta(hours=40)):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        cli.score_day(object(), model, fday, now=later)
    got = run_c(['score', '--day', fday.isoformat(), '--now', str(int(later.timestamp()))], CP)
    same('score output at %s' % later.isoformat(), out.getvalue().replace(PY, 'ROOT'), got.stdout.replace(CP, 'ROOT'))
    same('forecast feed with scores at %s' % later.isoformat(), norm(os.path.join(PY, feed_rel)), norm(os.path.join(CP, feed_rel)))
print('scores:', sum(1 for line in open(os.path.join(CP, feed_rel)) if 'ForecastScore' in line))
# ---- TAM / FAM cones on daily bars ----
HOLD_HEAD = 'Rank,Product,Name,Score,Rating\n'
for model in ('tam', 'fam'):
    hist = os.path.join(a.dir, 'screeners_' + model)
    os.makedirs(hist)
    for d in range(a.days):
        day = first_day + datetime.timedelta(days=d)
        for k in range(2 if d % 6 == 2 else 1):   # a second list the same day is ignored
            stamp = '%s_%02d%02d%02d' % (day.strftime('%Y%m%d'), rng.choice([0, 3, 9, 14, 20, 23]), rng.choice([10, 20, 40]), k)
            name = '%s_top10_%s.csv' % (model, stamp) + ('.gz' if d % 4 == 1 else '')
            text = HOLD_HEAD + ''.join('%d,%s,%s,%d,BUY\n' % (i + 1, p, p, 70 - i) for i, p in enumerate(rng.sample(PRODUCTS[1:], 6)))
            if name.endswith('.gz'):
                with gzip.open(os.path.join(hist, name), 'wt') as f:
                    f.write(text)
            else:
                open(os.path.join(hist, name), 'w').write(text)
    samples = cli.samples_from(hist, market=object(), model=model)
    fitted = F.fit_selected(samples, '2026-11-18', model)
    got = run_c(['fit', '--model', model, '--history', hist, '--fit-date', '2026-11-18'], CP)
    if got.returncode:
        print('c++ %s fit failed: %s' % (model, got.stderr[-400:]))
        bad += 1
        continue
    same('%s forecast_model.json (%d samples)' % (model, len(samples)), json.dumps(fitted, indent=1, sort_keys=True),
         open(os.path.join(CP, 'var', 'oca_cone', model, 'forecast_model.json')).read())
    print('%s heads:' % model, {h: ('dropped' if 'dropped' in hd else 'kept', hd['inner'], hd['outer']) for h, hd in fitted['heads'].items()})
    got = run_c(['backtest', '--model', model, '--history', hist], CP)
    same('%s backtest table' % model, json.dumps({'model': model, 'samples': len(samples),
                                                  'backtest': F.backtest(samples, model=model)}, indent=1) + '\n', got.stdout)
    rep = os.path.join(a.dir, 'reports_' + model)
    os.makedirs(rep)
    hgen = gen + datetime.timedelta(minutes=17)
    open(os.path.join(rep, '%s_summary.json' % model), 'w').write(json.dumps({'generated': hgen.strftime('%Y-%m-%d %H:%M:%S')}))
    open(os.path.join(rep, '%s_top10.csv' % model), 'w').write(
        HOLD_HEAD + ''.join('%d,%s,%s,%d,BUY\n' % (i + 1, p, p, 70 - i) for i, p in enumerate(PRODUCTS[1:9])))
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        cli.forecast_hold(object(), fitted, model, rep)
    got = run_c(['forecast', '--model', model, '--reports', rep, '--now', str(int(hgen.timestamp()))], CP)
    same('%s forecast output' % model, out.getvalue().replace(PY, 'ROOT'), got.stdout.replace(CP, 'ROOT'))
    same('%s forecast feed' % model, norm(os.path.join(PY, feed_rel)), norm(os.path.join(CP, feed_rel)))
later = gen + datetime.timedelta(days=16)
out = io.StringIO()
with contextlib.redirect_stdout(out):
    cli.score_day(object(), None, fday, now=later)
got = run_c(['score', '--day', fday.isoformat(), '--now', str(int(later.timestamp()))], CP)
same('score output, every model, 16 days later', out.getvalue().replace(PY, 'ROOT'), got.stdout.replace(CP, 'ROOT'))
same('forecast feed with every model scored', norm(os.path.join(PY, feed_rel)), norm(os.path.join(CP, feed_rel)))
print('scores:', sum(1 for line in open(os.path.join(CP, feed_rel)) if 'ForecastScore' in line))
print('cone parity: %d differ' % bad)
sys.exit(1 if bad else 0)
