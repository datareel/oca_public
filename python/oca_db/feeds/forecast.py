# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The forecast feed: one cone run per CIP list (oca_cone) -> ForecastDay > ForecastRun > Forecast > ForecastHorizon,
and ForecastScore under a horizon once its outcome is known.

  forecast:<day>                                   ForecastDay
  forecast:<day>:run:<stamp>                       ForecastRun   (CIP: stamp = the CIP list's)
  forecast:<day>:run:<tam|fam>:<stamp>             ForecastRun   (TAM / FAM: stamp = the run's)
  ...:<product>                                    Forecast      (CIP: pick = cip:<day>:run:<stamp>:pick:<product>;
                                                                  TAM / FAM: no pick reference yet)
  ...:<product>:<horizon>                          ForecastHorizon
  ...:<horizon>:score                              ForecastScore
"""

import datetime
import math

from oca_cone import spec

from .. import jsonl


def run_objects(day, stamp, picks, model=None, regime='btc_flat', btc_change=None, core='public', now=None, node=None,
                model_name='cip'):
    """picks: [{'product_id', 'price', 'sigma', 'hours_to_flat'}] at the list's time."""
    now = now or datetime.datetime.now(datetime.timezone.utc)
    cfg = spec.MODELS[model_name]
    root = 'forecast:%s' % day
    run = 'forecast:%s:run:%s' % (day, stamp) if model_name == 'cip' else 'forecast:%s:run:%s:%s' % (
        day, model_name, stamp)
    out = [jsonl.make('ForecastDay', root, time=now, node=node, src='oca_cone', day=str(day), forecasts=len(picks),
                      model_fit_date=(model or {}).get('fit_date', ''),
                      narrative='Forecast cones for %d picks on %s.' % (len(picks), day)),
           jsonl.make('ForecastRun', run, root, time=now, node=node, src='oca_cone', stamp=stamp, trading_day=str(day),
                      core=core, regime=regime, btc_change_24h=btc_change,
                      model_format=(model or {}).get('format', spec.MODEL_FORMAT), model=model_name,
                      narrative='%s cones of the %s list (BTC regime %s).' % (model_name.upper(), stamp, regime))]
    heads = (model or {}).get('heads') or {}
    for p in picks:
        fid = '%s:%s' % (run, p['product_id'])
        out.append(jsonl.make('Forecast', fid, run, time=now, node=node, src='oca_cone', product_id=p['product_id'],
                              price=p['price'], sigma=p['sigma'], hours_to_flat=p['hours_to_flat'],
                              pick=('cip:%s:run:%s:pick:%s' % (day, stamp, p['product_id'])) if model_name == 'cip'
                              else '',
                              narrative='%s from %s, %s volatility %.2f%%.' % (
                                  p['product_id'], p['price'], 'hourly' if cfg['bar_hours'] == 1 else 'daily',
                                  100 * p['sigma'])))
        for h in cfg['horizons']:
            hours = spec.horizon_hours(h, p['hours_to_flat'], model_name)
            logq = spec.evaluate(model, p['sigma'], h, hours, regime, cfg['bar_hours'])
            q = spec.to_prices(p['price'], logq)
            head = 'base' if (not heads.get(h) or heads[h].get('dropped')) else 'model'
            out.append(jsonl.make('ForecastHorizon', '%s:%s' % (fid, h), fid, time=now, node=node, src='oca_cone',
                                  horizon=h, hours=hours, head=head, log_q=logq, **q,
                                  narrative='%s %s: 80%% of past outcomes like this fell between %.6g and %.6g, '
                                            'median %.6g (%s cone).' % (p['product_id'], h, q['q10'], q['q90'],
                                                                        q['q50'], head)))
    return out


def score_object(horizon_id, actual, price, logq, base_logq, scored_time, node=None):
    """A horizon's score once the actual price is known (interval score of the 10-90% band, model and base)."""
    from oca_cone.fit import interval_score
    r = math.log(actual / price)
    return jsonl.make('ForecastScore', horizon_id + ':score', horizon_id, node=node, src='oca_cone', actual=actual,
                      ret=r, interval=interval_score(r, logq[0], logq[4]),
                      interval_base=interval_score(r, base_logq[0], base_logq[4]), in80=logq[0] <= r <= logq[4],
                      in50=logq[1] <= r <= logq[3], scored_time=scored_time,
                      narrative='Actual %.6g (%+.2f%%): %s the 80%% band.' % (
                          actual, 100 * r, 'inside' if logq[0] <= r <= logq[4] else 'outside'))
