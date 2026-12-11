# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Every command takes --model cip|tam|fam (default cip): CIP on hourly bars, TAM and FAM on Coinbase daily bars.

python3 -m oca_cone fit [--history DIR]        samples from the model's archived lists + bars, fit_selected, write
                                               the model file: var/oca_cone/forecast_model.json (CIP),
                                               var/oca_cone/<tam|fam>/forecast_model.json
python3 -m oca_cone backtest [--history DIR]   the walk-forward table only
python3 -m oca_cone forecast [--reports DIR]   the cone of every pick of the current list, written to the forecast
                                               feed (BTC regime: CIP from cip_market.json, TAM / FAM from BTC's last
                                               daily bar)
python3 -m oca_cone score [--day D]            score the day's horizons that have ended (oca_prod's rule), every model
"""

import argparse
import datetime
import json
import os
import sys
from pathlib import Path

from oca_common import clock, paths

from . import fit as F
from . import spec


def _bars(market, product, start, end, granularity='ONE_HOUR'):
    """[(start epoch, close)]: hourly through the bar store, daily straight from the providers."""
    if granularity == 'ONE_DAY':
        rows = market.candles(product, 'ONE_DAY', start, end)
    else:
        from oca_market.bars import BarStore
        rows = BarStore(market).candles(product, 'ONE_HOUR', start, end)
    out = []
    for r in rows:
        t = datetime.datetime.strptime(r['start'], '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=datetime.timezone.utc)
        out.append((t.timestamp(), r['close']))
    return out


def model_path(model):
    base = Path(paths.folder('var')) / 'oca_cone'
    return base / 'forecast_model.json' if model == 'cip' else base / model / 'forecast_model.json'


def default_history(model):
    return os.path.join(paths.folder('screeners'), model, 'reports', 'archive', 'history')


def btc_daily_change(btc_daily, origin_ts):
    done = [c for t, c in btc_daily if t + 86400 <= origin_ts]
    return (done[-1] / done[-2] - 1) if len(done) >= 2 and done[-2] > 0 else None


def samples_from(history, market=None, model='cip'):
    from oca_apis.providers import registry
    market = market or registry.MarketData()
    lists = F.archived_lists(history, model)
    if not lists:
        return []
    if model != 'cip':
        return _hold_samples(lists, market, model)
    first = min(lists)
    start = datetime.datetime.combine(datetime.date.fromisoformat(first), datetime.time(0), clock.UTC) - \
        datetime.timedelta(days=3)
    end = datetime.datetime.now(datetime.timezone.utc)
    cache = {}
    btc = _bars(market, 'BTC-USD', start, end)
    out = []
    for day, (stamp, rows) in sorted(lists.items()):
        origin = datetime.datetime.strptime(stamp, '%Y%m%d_%H%M%S').replace(tzinfo=clock.ET).timestamp()
        bp = [c for t, c in btc if t + 3600 <= origin]
        bchg = (bp[-1] / bp[-25] - 1) if len(bp) > 25 else None
        for row in rows:
            p = row.get('Product')
            if p not in cache:
                try:
                    cache[p] = _bars(market, p, start, end)
                except Exception as error:   # noqa: BLE001 - a coin without bars is left out
                    print('no bars for %s: %s' % (p, error), file=sys.stderr)
                    cache[p] = []
            s = F.sample(row, stamp, cache[p], bchg)
            if s:
                out.append(s)
    return out


def _hold_samples(lists, market, model):
    cfg = spec.MODELS[model]
    first = min(lists)
    start = datetime.datetime.combine(datetime.date.fromisoformat(first), datetime.time(0), clock.UTC) - \
        datetime.timedelta(days=cfg['rv_bars'] + 5)
    end = datetime.datetime.now(datetime.timezone.utc)
    btc = _bars(market, 'BTC-USD', start, end, 'ONE_DAY')
    cache, out = {}, []
    for day, (stamp, rows) in sorted(lists.items()):
        o = datetime.datetime.strptime(stamp, '%Y%m%d_%H%M%S').replace(tzinfo=clock.ET).timestamp()
        bchg = btc_daily_change(btc, o)
        for row in rows:
            p = row.get('Product')
            if p not in cache:
                try:
                    cache[p] = _bars(market, p, start, end, 'ONE_DAY')
                except Exception as error:   # noqa: BLE001
                    print('no bars for %s: %s' % (p, error), file=sys.stderr)
                    cache[p] = []
            s = F.sample_hold(row, stamp, cache[p], bchg, model)
            if s:
                out.append(s)
    return out


def main(argv=None):
    p = argparse.ArgumentParser(prog='python3 -m oca_cone')
    sub = p.add_subparsers(dest='cmd', required=True)
    for c in ('fit', 'backtest', 'forecast', 'score'):
        s = sub.add_parser(c)
        s.add_argument('--model', choices=sorted(spec.MODELS), default='cip')
        if c in ('fit', 'backtest'):
            s.add_argument('--history')
        if c == 'forecast':
            s.add_argument('--reports')
        if c == 'score':
            s.add_argument('--day')
    args = p.parse_args(argv)
    if args.cmd in ('fit', 'backtest'):
        samples = samples_from(args.history or default_history(args.model), model=args.model)
        if args.cmd == 'backtest':
            print(json.dumps({'model': args.model, 'samples': len(samples),
                              'backtest': F.backtest(samples, model=args.model)}, indent=1))
            return 0
        fitted = F.fit_selected(samples, clock.oca_day().isoformat(), args.model)
        path = model_path(args.model)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(fitted, indent=1, sort_keys=True))
        print(json.dumps({h: {k: v for k, v in hd.items() if k != 'lean'} for h, hd in fitted['heads'].items()},
                         indent=1))
        return 0
    from oca_apis.providers import registry
    md = registry.MarketData()
    if args.cmd == 'score':
        return score_day(md, None, datetime.date.fromisoformat(args.day) if args.day else clock.oca_day())
    path = model_path(args.model)
    fitted = json.loads(path.read_text()) if path.exists() else None
    reports = args.reports or os.path.join(paths.folder('screeners'), args.model, 'reports')
    if args.model == 'cip':
        return forecast_list(md, fitted, reports)
    return forecast_hold(md, fitted, args.model, reports)


def forecast_list(md, model, reports):
    """The cones of the current CIP list, printed and written to the forecast feed. The origin is the list's run
    time (cip_market.json Generated); the BTC regime is its BTC_Change_24h (as oca_prod)."""
    import csv
    from oca_db import jsonl
    from oca_db.feeds import forecast as feed
    market = json.load(open(os.path.join(reports, 'cip_market.json')))
    generated = datetime.datetime.strptime(market['Generated'], '%Y-%m-%d %H:%M:%S').replace(tzinfo=clock.ET)
    stamp = generated.strftime('%Y%m%d_%H%M%S')
    btc = market.get('BTC_Change_24h')
    btc = float(btc) if btc is not None else None
    regime = spec.regime(btc)
    day = datetime.date.fromisoformat(str(market['Trading_Day'])[:10])
    rows = list(csv.DictReader(open(os.path.join(reports, 'cip_daytrade_top10.csv'))))
    picks = []
    o = generated.timestamp()
    for r in rows:
        bars = _bars(md, r['Product'], generated.astimezone(clock.UTC) - datetime.timedelta(days=3),
                     generated.astimezone(clock.UTC))
        closes = [c for t, c in bars if t + 3600 <= o]
        if not closes or not closes[-1] > 0:
            continue
        flat = clock.flatten_at(day)
        picks.append({'product_id': r['Product'], 'price': closes[-1], 'sigma': spec.sigma(closes[-(spec.RV_BARS + 1):]),
                      'hours_to_flat': (flat - generated).total_seconds() / 3600})
    objs = feed.run_objects(day, stamp, picks, model, regime, btc)
    path, n = jsonl.append('forecast', day, objs)
    for p in picks:
        cone = {h: spec.to_prices(p['price'], spec.evaluate(model, p['sigma'], h,
                                                           spec.horizon_hours(h, p['hours_to_flat']), regime))
                for h in spec.HORIZONS}
        print(p['product_id'], json.dumps({h: {k: round(v, 6) for k, v in c.items()} for h, c in cone.items()}))
    print('%s: %d new objects' % (path, n))
    return 0


def forecast_hold(md, fitted, model, reports):
    """The cones of the current TAM / FAM top 10: the origin is the run time (<model>_summary.json generated), the
    price and sigma from the daily bars that ended by then, the regime from BTC's last daily bar."""
    import csv
    from oca_db import jsonl
    from oca_db.feeds import forecast as feed
    cfg = spec.MODELS[model]
    summary = json.load(open(os.path.join(reports, '%s_summary.json' % model)))
    generated = datetime.datetime.strptime(summary['generated'], '%Y-%m-%d %H:%M:%S').replace(tzinfo=clock.ET)
    stamp = generated.strftime('%Y%m%d_%H%M%S')
    o = generated.timestamp()
    start = generated.astimezone(clock.UTC) - datetime.timedelta(days=cfg['rv_bars'] + 5)
    btc = btc_daily_change(_bars(md, 'BTC-USD', start, generated.astimezone(clock.UTC), 'ONE_DAY'), o)
    regime = spec.regime(btc)
    rows = list(csv.DictReader(open(os.path.join(reports, '%s_top10.csv' % model))))
    picks = []
    for r in rows:
        bars = _bars(md, r['Product'], start, generated.astimezone(clock.UTC), 'ONE_DAY')
        closes = [c for t, c in bars if t + 86400 <= o]
        if not closes or not closes[-1] > 0:
            continue
        picks.append({'product_id': r['Product'], 'price': closes[-1],
                      'sigma': spec.sigma(closes[-(cfg['rv_bars'] + 1):], cfg['rv_bars']), 'hours_to_flat': 0.0})
    day = clock.oca_day(generated)
    objs = feed.run_objects(day, stamp, picks, fitted, regime, btc, model_name=model)
    path, n = jsonl.append('forecast', day, objs)
    print('%s %d picks -> %s: %d new objects' % (model, len(picks), path, n))
    return 0


def score_day(md, model, day, now=None):
    """Score every ForecastHorizon of the day whose end has passed and has no score yet: actual = the close of the
    last hourly bar that ended after the origin and at or before the end; scored_time = that bar's end (UTC ISO).
    The same rule as oca_prod's `oca_cone score`."""
    from oca_db import jsonl
    from oca_db.feeds import forecast as feed
    now = now or datetime.datetime.now(datetime.timezone.utc)
    path = jsonl.feed_path('forecast', day)
    rows = jsonl.read(path)
    have = {r['event_id'] for r in rows}
    runs = {r['event_id']: r for r in rows if r['class'] == 'ForecastRun'}
    fcs = {r['event_id']: r for r in rows if r['class'] == 'Forecast'}
    cache, new = {}, []
    for h in [r for r in rows if r['class'] == 'ForecastHorizon']:
        if h['event_id'] + ':score' in have:
            continue
        f = fcs[h['parent']]
        run = runs[f['parent']]
        mdl = run.get('model') or 'cip'
        bar = spec.MODELS[mdl]['bar_hours'] * 3600
        origin = datetime.datetime.strptime(run['stamp'], '%Y%m%d_%H%M%S').replace(tzinfo=clock.ET)
        if h['horizon'] == 'flat':
            end = clock.flatten_at(datetime.date.fromisoformat(run['trading_day']))
        else:
            end = origin + datetime.timedelta(hours=h['hours'])
        if end > now:
            continue
        pid = f['product_id']
        if (pid, mdl) not in cache:
            cache[(pid, mdl)] = _bars(md, pid, origin.astimezone(clock.UTC) - datetime.timedelta(seconds=2 * bar), now,
                                      spec.MODELS[mdl]['granularity'])
        o, e = origin.timestamp(), end.timestamp()
        done = [(t, c) for t, c in cache[(pid, mdl)] if o < t + bar <= e]
        if not done or not done[-1][1] > 0:
            continue
        t, actual = done[-1]
        scored = datetime.datetime.fromtimestamp(t + bar, clock.UTC).strftime('%Y-%m-%dT%H:%M:%SZ')
        base = spec.baseline(f['sigma'], h['hours'] / spec.MODELS[mdl]['bar_hours'])
        new.append(feed.score_object(h['event_id'], actual, f['price'], h['log_q'], base, scored))
    path, n = jsonl.append('forecast', day, new)
    print('%s: %d horizons scored' % (path, n))
    return 0
