# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Fitting forecast_model.json from archived CIP lists and hourly bars, and the walk-forward backtest that decides which
heads stay.

Samples: every pick of the first list of each plan day it appears on (cip_daytrade_top10_<stamp>.csv[.gz] in the CIP
archive history), origin = that list's run time. Labels: the log return from the origin price to the close of the
bar ending at origin + 1 / 4 / 12 hours, and to the last bar before the 23:55 flatten (cut at the data's end).
Every return is scaled by the origin sigma (z = r / (sigma * sqrt(hours))).

Heads per horizon:
  inner, outer   band factors: the scale that puts 50% / 80% of the samples' z inside the 25-75% / 10-90% normal
                 bands (clamped to CAL_MIN..CAL_MAX), shrunk toward 1 by n / (n + 50)
  lean           per BTC regime: the median z, shrunk toward 0 by n / (n + 200)
Selection: a walk-forward backtest (fit on the days before, score the day) keeps a horizon's head only if its mean
10-90% interval score beats the baseline's out of sample with at least SELECT_MIN_N scored samples; else that horizon
is the plain volatility cone. So the model is never knowingly worse than the baseline.
"""

from __future__ import annotations

import datetime
import glob
import gzip
import json
import math
import os
import re
from statistics import median

from . import spec

LIST_RE = re.compile(r'cip_daytrade_top10_(\d{8}_\d{6})\.csv(?:\.gz)?$')
HOLD_RE = {m: re.compile(r'%s_top10_(\d{8}_\d{6})\.csv(?:\.gz)?$' % m) for m in ('tam', 'fam')}
SHRINK_BAND, SHRINK_LEAN = 50.0, 200.0
SELECT_MIN_N = 30


def archived_lists(folder, model='cip'):
    """{day: (stamp, rows)} of the first list of each day: CIP's plan day; TAM's / FAM's run day (US Eastern)."""
    import csv
    import io
    out = {}
    pattern = 'cip_daytrade_top10_*.csv*' if model == 'cip' else '%s_top10_*.csv*' % model
    rx = LIST_RE if model == 'cip' else HOLD_RE[model]
    for path in sorted(glob.glob(os.path.join(folder, pattern))):
        m = rx.search(os.path.basename(path))
        if not m:
            continue
        raw = gzip.open(path, 'rt') if path.endswith('.gz') else open(path)
        with raw as f:
            rows = list(csv.DictReader(io.StringIO(f.read())))
        if not rows:
            continue
        if model == 'cip':
            day = (rows[0].get('Trading_Day') or '')[:10]
        else:
            day = '%s-%s-%s' % (m.group(1)[:4], m.group(1)[4:6], m.group(1)[6:8])
        if day and day not in out:
            out[day] = (m.group(1), rows)
    return out


def _float(x):
    try:
        f = float(x)
    except (TypeError, ValueError):
        return None
    return None if f != f else f


def sample(row, stamp, bars, btc_change=None):
    """One sample from a pick and its hourly bars [(start_utc_epoch, close)]; None without enough bars."""
    from oca_common import clock
    origin = datetime.datetime.strptime(stamp, '%Y%m%d_%H%M%S').replace(tzinfo=clock.ET)
    o = origin.timestamp()
    past = [(t, c) for t, c in bars if t + 3600 <= o]
    if len(past) < 4:
        return None
    price = past[-1][1]
    if not price > 0:
        return None
    sig = spec.sigma([c for _, c in past][-(spec.RV_BARS + 1):])
    day = datetime.date.fromisoformat(row['Trading_Day'][:10])
    flat = clock.flatten_at(day).timestamp()
    hours_to_flat = (flat - o) / 3600
    z, ret = {}, {}
    for h in spec.HORIZONS:
        hh = spec.horizon_hours(h, hours_to_flat)
        end = flat if h == 'flat' else o + hh * 3600
        later = [(t, c) for t, c in bars if t + 3600 <= end and t + 3600 > past[-1][0] + 3600]
        if not later or (h != 'flat' and later[-1][0] + 3600 < end - 1800):
            continue
        if not later[-1][1] > 0:
            continue
        r = math.log(later[-1][1] / price)
        ret[h] = r
        z[h] = r / (sig * math.sqrt(hh))
    if not z:
        return None
    return {'day': str(day), 'product': row['Product'], 'stamp': stamp, 'price': price, 'sigma': sig,
            'hours_to_flat': hours_to_flat, 'regime': spec.regime(btc_change), 'z': z, 'ret': ret}


def sample_hold(row, stamp, bars, btc_change=None, model='tam'):
    """One TAM / FAM sample from a pick and its DAILY bars [(start_utc_epoch, close)] (a bar ends 24 hours after its
    start): the origin price is the close of the last bar that ended at or before the list's run time; each horizon's
    label is the close of the last bar that ended at or before origin + horizon, and that bar must end within the
    last bar length before it (end - bar < bar end <= end), so a run at 14:37 ET is labelled by the daily close
    (00:00 UTC) just before its horizon ends. None without 4 past bars or a usable price."""
    from oca_common import clock
    cfg = spec.MODELS[model]
    bar = cfg['bar_hours'] * 3600
    origin = datetime.datetime.strptime(stamp, '%Y%m%d_%H%M%S').replace(tzinfo=clock.ET)
    o = origin.timestamp()
    past = [(t, c) for t, c in bars if t + bar <= o]
    if len(past) < 4:
        return None
    price = past[-1][1]
    if not price > 0:
        return None
    sig = spec.sigma([c for _, c in past][-(cfg['rv_bars'] + 1):], cfg['rv_bars'])
    z, ret = {}, {}
    for h in cfg['horizons']:
        hh = float(cfg['hours'][h])
        end = o + hh * 3600
        later = [(t, c) for t, c in bars if t + bar <= end and t > past[-1][0]]
        if not later or later[-1][0] + bar <= end - bar:
            continue
        if not later[-1][1] > 0:
            continue
        r = math.log(later[-1][1] / price)
        ret[h] = r
        z[h] = r / (sig * math.sqrt(hh / cfg['bar_hours']))
    if not z:
        return None
    return {'day': '%s-%s-%s' % (stamp[:4], stamp[4:6], stamp[6:8]), 'product': row['Product'], 'stamp': stamp,
            'price': price, 'sigma': sig, 'hours_to_flat': 0.0, 'regime': spec.regime(btc_change), 'z': z, 'ret': ret}


def _band_scale(zs, inner):
    """The factor that puts 50% (inner) / 80% (outer) of |z| inside the normal band."""
    if not zs:
        return 1.0
    target = 0.6744897501960817 if inner else 1.2815515655446004
    q = sorted(abs(v) for v in zs)[min(len(zs) - 1, int(len(zs) * (0.5 if inner else 0.8)))]
    return max(spec.CAL_MIN, min(spec.CAL_MAX, q / target)) if q > 0 else 1.0


def fit(samples, fit_date='', model='cip'):
    heads = {}
    for h in spec.MODELS[model]['horizons']:
        zs = [s['z'][h] for s in samples if h in s['z']]
        n = len(zs)
        if not n:
            continue
        w = n / (n + SHRINK_BAND)
        inner = 1 + w * (_band_scale(zs, True) - 1)
        outer = 1 + w * (_band_scale(zs, False) - 1)
        lean = {}
        for reg in spec.REGIMES:
            rz = [s['z'][h] for s in samples if h in s['z'] and s['regime'] == reg]
            if rz:
                lean[reg] = round(len(rz) / (len(rz) + SHRINK_LEAN) * median(rz), 5)
        heads[h] = {'n': n, 'inner': round(inner, 4), 'outer': round(outer, 4), 'lean': lean}
    out = {'format': spec.MODEL_FORMAT, 'fit_date': fit_date, 'samples': len(samples), 'heads': heads}
    if model != 'cip':           # (CIP's file keeps its bytes: oca_prod's parity)
        out['model'] = model
    return out


def interval_score(y, lo, hi, alpha=0.2):
    return (hi - lo) + (2 / alpha) * max(0.0, lo - y) + (2 / alpha) * max(0.0, y - hi)


def backtest(samples, min_train_days=5, model='cip'):
    cfg = spec.MODELS[model]
    bh = cfg['bar_hours']
    days = sorted({s['day'] for s in samples})
    rows = {h: {'model': [], 'base': [], 'cover80': [], 'cover50': []} for h in cfg['horizons']}
    for i, day in enumerate(days):
        if i < min_train_days:
            continue
        fitted = fit([s for s in samples if s['day'] < day], model=model)
        for s in samples:
            if s['day'] != day:
                continue
            for h, r in s['ret'].items():
                hh = spec.horizon_hours(h, s['hours_to_flat'], model)
                q = spec.evaluate(fitted, s['sigma'], h, hh, s['regime'], bh)
                b = spec.baseline(s['sigma'], hh / bh)
                rows[h]['model'].append(interval_score(r, q[0], q[4]))
                rows[h]['base'].append(interval_score(r, b[0], b[4]))
                rows[h]['cover80'].append(1.0 if q[0] <= r <= q[4] else 0.0)
                rows[h]['cover50'].append(1.0 if q[1] <= r <= q[3] else 0.0)
    out = {}
    for h, r in rows.items():
        n = len(r['model'])
        if not n:
            out[h] = {'n': 0}
            continue
        m, b = sum(r['model']) / n, sum(r['base']) / n
        out[h] = {'n': n, 'interval_model': m, 'interval_base': b, 'skill': 1 - m / b if b else None,
                  'coverage_80': sum(r['cover80']) / n, 'coverage_50': sum(r['cover50']) / n}
    return out


def fit_selected(samples, fit_date='', model='cip'):
    """The fit, with each horizon's head kept only where the backtest shows it beats the baseline."""
    fitted = fit(samples, fit_date, model)
    bt = backtest(samples, model=model)
    fitted['backtest'] = bt
    for h in list(fitted['heads']):
        b = bt.get(h) or {}
        if b.get('n', 0) < SELECT_MIN_N or (b.get('skill') or 0) <= 0:
            fitted['heads'][h]['dropped'] = 'not better than the volatility cone out of sample (n %d, skill %s)' % (
                b.get('n', 0), None if b.get('skill') is None else round(b['skill'], 4))
            fitted['heads'][h].update(inner=1.0, outer=1.0, lean={})
    return fitted
