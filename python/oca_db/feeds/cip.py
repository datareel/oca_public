# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The CIP run database feed from a CIP run's files (screeners/cip/reports): one CipDay per OCA day, a CipRun per run,
a ScanRow per analyzed coin, a ListPick per day trade pick (with its BlockLevel rows), and PickOutcome rows from the
validation files. Narratives are plain words (the OODB rule): what the run saw, why a coin was picked, how it went.

  cip:<day>                                   CipDay
  cip:<day>:run:<stamp>                       CipRun     (stamp = YYYYMMDD_HHMMSS of the run, ET)
  cip:<day>:run:<stamp>:scan:<product>        ScanRow
  cip:<day>:run:<stamp>:pick:<product>        ListPick   (scan = its ScanRow)
  cip:<day>:run:<stamp>:pick:<product>:<blk>  BlockLevel
  cip:<day>:outcome:<product>                 PickOutcome (pick = the ListPick it replays)
"""

import datetime
import json
from pathlib import Path

import pandas as pd

from .. import jsonl, spec


def _rows(path):
    if not Path(path).exists():
        return []
    return pd.read_csv(path, float_precision='round_trip').to_dict(orient='records')


def _members(row, columns):
    unknown = [c for c in row if c not in columns]
    if unknown:
        raise ValueError('columns not in the spec (add them to oca_db.spec and oca_prod): %s' % ', '.join(unknown))
    return {spec.member_name(c): v for c, v in row.items()}


def _num(v):
    try:
        f = float(v)
    except (TypeError, ValueError):
        return None
    return None if f != f else f


def run_objects(reports, stamp, core='', node=None):
    """The objects of one CIP run (the files in `reports` as that run wrote them)."""
    reports = Path(reports)
    market = json.loads((reports / 'cip_market.json').read_text()) if (reports / 'cip_market.json').exists() else {}
    day = str(market.get('Trading_Day') or '')[:10]
    if not day:
        raise ValueError('%s: cip_market.json has no Trading_Day' % reports)
    when = datetime.datetime.strptime(stamp, '%Y%m%d_%H%M%S')
    from oca_common import clock
    when = when.replace(tzinfo=clock.ET).astimezone(datetime.timezone.utc)
    root, run = 'cip:%s' % day, 'cip:%s:run:%s' % (day, stamp)
    scans = _rows(reports / 'cip_candidates.csv')
    picks = _rows(reports / 'cip_daytrade_top10.csv')
    blocks = _rows(reports / 'cip_daytrade_levels_24h.csv')
    fg = market.get('Fear_Greed') or {}
    peak = market.get('Market_Peak_Status') or {}
    out = [jsonl.make('CipDay', root, time=when, node=node, src='cip_market.json', day=day,
                      weekend=market.get('Weekend'), flatten_time=market.get('Flatten_Time', ''),
                      narrative='CIP plans for %s, flattened by %s ET%s.' % (
                          day, market.get('Flatten_Time', '23:55'), ' (a weekend day)' if market.get('Weekend') else ''))]
    top = ', '.join(p['Product'] for p in picks[:5])
    out.append(jsonl.make(
        'CipRun', run, root, time=when, node=node, src='cip_market.json', stamp=stamp,
        generated=market.get('Generated', ''), trading_day=day, core=core, analyzed=len(scans), picks=len(picks),
        session=market.get('Session', ''), sessions=market.get('Sessions') or [], btc_price=market.get('BTC_Price'),
        btc_change_24h=market.get('BTC_Change_24h'), fear_greed=fg.get('value'), fear_greed_label=fg.get('label', ''),
        market_peak=market.get('Market_Peak', ''), market_peak_state=peak.get('state', ''),
        narrative='Run %s: %d coins analyzed in the %s session, %d picks%s; BTC %s over 24 hours.' % (
            stamp, len(scans), market.get('Session', '?'), len(picks), (' led by ' + top) if top else '',
            ('%+.1f%%' % (100 * market['BTC_Change_24h'])) if _num(market.get('BTC_Change_24h')) is not None
            else 'unknown')))
    for r in scans:
        m = _members(r, spec.SCAN_COLUMNS)
        out.append(jsonl.make('ScanRow', '%s:scan:%s' % (run, r['Product']), run, time=when, node=node,
                              src='cip_candidates.csv',
                              narrative='%s scored %s (%s): %s' % (r['Product'], r.get('CIP_Score'), r.get('Action'),
                                                                  r.get('Reasons') or 'no reasons'), **m))
    by_block = {}
    for b in blocks:
        by_block.setdefault(b['Product'], []).append(b)
    for r in picks:
        pid = r['Product']
        pick = '%s:pick:%s' % (run, pid)
        m = _members(r, spec.PICK_COLUMNS)
        warn = r.get('Warnings') if isinstance(r.get('Warnings'), str) and r.get('Warnings') else 'no warnings'
        out.append(jsonl.make(
            'ListPick', pick, run, time=when, node=node, src='cip_daytrade_top10.csv', scan='%s:scan:%s' % (run, pid),
            narrative='Rank %s %s: day trade score %s, collapse risk %s; buy from %s, add at %s, stop %s, sell %s to '
                      '%s; window %s; %s.' % (r.get('DT_Rank'), pid, r.get('Day_Trade_Score'), r.get('Collapse_Risk'),
                                               r.get('Buy_Start'), r.get('Add_Price'), r.get('Stop_Exit'),
                                               r.get('Sell_Target_1'), r.get('Sell_Target_4'),
                                               r.get('Entry_Window') or 'none', warn), **m))
        for b in by_block.get(pid, []):
            mb = _members(b, spec.BLOCK_COLUMNS)
            out.append(jsonl.make('BlockLevel', '%s:%s' % (pick, b['Block']), pick, time=when, node=node,
                                  src='cip_daytrade_levels_24h.csv',
                                  narrative='%s %s block %s-%s: buy %s, stop %s, sell %s / %s.' % (
                                      pid, b['Block'], b.get('Start'), b.get('End'), b.get('Buy'), b.get('Stop'),
                                      b.get('Sell_1'), b.get('Sell_2')), **mb))
    return day, out


def outcome_objects(validation_csv, list_stamp, node=None):
    """PickOutcome rows from a validation file (cip_validation_<day>.csv) of the list made at list_stamp."""
    rows = _rows(validation_csv)
    out = []
    day = None
    for r in rows:
        day = str(r['Trading_Day'])[:10]
        m = _members(r, spec.OUTCOME_COLUMNS)
        pick = 'cip:%s:run:%s:pick:%s' % (day, list_stamp, r['Product'])
        out.append(jsonl.make('PickOutcome', 'cip:%s:outcome:%s' % (day, r['Product']), 'cip:%s' % day, node=node,
                              src=Path(validation_csv).name, pick=pick,
                              narrative='%s on %s: %s, %s.' % (r['Product'], day, r.get('Outcome'),
                                                               r.get('Why') or r.get('Exit_Reason') or ''), **m))
    return day, out


def feed_run(reports, stamp, core='', env=None):
    day, objs = run_objects(reports, stamp, core)
    return jsonl.append('cip', datetime.date.fromisoformat(day), objs, env)
