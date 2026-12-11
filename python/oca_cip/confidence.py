# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Confidence model: what the validation results teach us (as OSA SIP's, adapted to 24/7 crypto).

It reads the learning databases (validation/learning.jsonl: one line per past day trade pick with its
features and its real result; validation/learning_blocks.jsonl: one line per pick per block of the
24 hour day) and works out:

  - how often the day trade picks actually won, the average win and loss, and the expectancy (average
    result per trade taken)
  - a confidence level 0-100 from the win rate, how many results we have, and the expectancy
  - score calibration: whether a higher day trade score really did win more often
  - win rate by condition (collapse risk, warnings, peak hours at list time, weekend, entry style)
  - win rate by block of the day (Asia, Europe, US, US evening, Asia evening), in and out of peak hours
  - the planned adjustments those patterns suggest

Rules based and fully explainable: every number comes straight from the recorded results. Nothing
here is a prediction or financial advice.
"""

from __future__ import annotations

import json
import logging
import statistics
from pathlib import Path

from .daytrade import BLOCKS

log = logging.getLogger('oca_cip.confidence')

WIN = 0.002        # net above this counts as a win
SCORE_BANDS = [(0, 40, '0-40'), (40, 55, '40-55'), (55, 70, '55-70'), (70, 101, '70+')]
MIN_SAMPLE = 20    # results needed before the confidence level stops being held back


def load_records(path: Path, lookback_days: int = 0) -> list[dict]:
    """Every record of a learning database; with lookback_days, only the newest that many trading days."""
    if not path.exists():
        return []
    records = []
    for line in path.read_text(encoding='utf-8').splitlines():
        try:
            records.append(json.loads(line))
        except json.JSONDecodeError:
            continue
    if lookback_days and records:
        days = sorted({r.get('trading_day') for r in records if r.get('trading_day')}, reverse=True)
        keep = set(days[:lookback_days])
        records = [r for r in records if r.get('trading_day') in keep]
    return records


def _rate(rows: list[dict]) -> dict:
    """Win rate and average result over the taken trades in rows."""
    taken = [r for r in rows if r.get('entered')]
    nets = [r['net_pct'] for r in taken if r.get('net_pct') is not None]
    wins = [n for n in nets if n > WIN]
    losses = [n for n in nets if n <= WIN]
    dollars = [r['net_dollars'] for r in taken if r.get('net_dollars') is not None]
    return {'picks': len(rows), 'taken': len(taken), 'wins': len(wins),
            'win_rate': round(len(wins) / len(nets), 4) if nets else None,
            'avg_win': round(statistics.mean(wins), 4) if wins else None,
            'avg_loss': round(statistics.mean(losses), 4) if losses else None,
            'expectancy': round(statistics.mean(nets), 4) if nets else None,
            'avg_dollars': round(statistics.mean(dollars), 2) if dollars else None,
            'net_dollars': round(sum(dollars), 2) if dollars else 0.0}


def by_group(records: list[dict], key) -> list[dict]:
    """Win rate per value of key(record), biggest group first."""
    groups: dict = {}
    for r in records:
        groups.setdefault(key(r), []).append(r)
    out = [{'group': g, **_rate(rows)} for g, rows in groups.items() if g not in (None, '')]
    return sorted(out, key=lambda d: (-d['taken'], str(d['group'])))


def calibration(records: list[dict]) -> list[dict]:
    """Actual win rate for each day trade score band: does a higher score really win more?"""
    out = []
    for lo, hi, label in SCORE_BANDS:
        band = [r for r in records if r.get('predicted_score') is not None and lo <= r['predicted_score'] < hi]
        if band:
            out.append({'band': label, **_rate(band)})
    return out


def _feature(r: dict, key: str):
    return (r.get('features') or {}).get(key)


def _truthy(value) -> bool:
    return value in (True, 'True', 'true', 1, '1')


def patterns(records: list[dict]) -> dict:
    """Win rate by collapse risk, warnings, peak hours at list time, weekend and entry style."""
    peak = {'in': 'in peak hours', 'next': 'peak hours ahead', 'none': 'no peak window'}
    return {
        'collapse_risk': by_group(records, lambda r: _feature(r, 'Collapse_Risk')),
        'warning': by_group(records, lambda r: 'had a warning' if (_feature(r, 'Warning_Count') or 0) else 'no warning'),
        'peak': by_group(records, lambda r: peak.get(str(_feature(r, 'Peak_State')), 'no peak window')),
        'weekend': by_group(records, lambda r: 'weekend' if _truthy(_feature(r, 'Weekend')) else 'weekday'),
        'entry_style': by_group(records, lambda r: _feature(r, 'Entry_Style')),
    }


def blocks(block_records: list[dict]) -> list[dict]:
    """Win rate for each block of the 24 hour day, in time order, with its in-peak-hours split."""
    out = []
    for name, start, end in BLOCKS:
        rows = [r for r in block_records if r.get('block') == name]
        if not rows:
            continue
        peak = [r for r in rows if _truthy(r.get('in_peak'))]
        off = [r for r in rows if not _truthy(r.get('in_peak'))]
        out.append({'group': name, 'start': start, 'end': end, **_rate(rows),
                    'peak_win_rate': _rate(peak)['win_rate'], 'peak_taken': _rate(peak)['taken'],
                    'off_win_rate': _rate(off)['win_rate'], 'off_taken': _rate(off)['taken']})
    return out


def confidence_level(overall: dict, calib: list[dict]) -> dict:
    """
    0-100 confidence in the model, with a label:
      win rate        up to 55  (60% win rate or better scores full)
      expectancy      up to 30  (average +1.5% per trade or better scores full)
      calibration     up to 15  (top score band wins more than the bottom band)
    Scaled down while there are fewer than MIN_SAMPLE results, so a tiny sample never looks certain.
    """
    taken = overall['taken']
    if not taken:
        return {'score': 0.0, 'label': 'No data', 'basis': 'No validated trades yet', 'sample': 0,
                'provisional': True}
    win = overall['win_rate'] or 0
    exp = overall['expectancy'] or 0
    raw = 55 * min(win / 0.60, 1.0) + 30 * max(0.0, min(exp / 0.015, 1.0))
    if len(calib) >= 2 and calib[-1]['win_rate'] is not None and calib[0]['win_rate'] is not None:
        raw += 15.0 if calib[-1]['win_rate'] > calib[0]['win_rate'] else 5.0
    provisional = taken < MIN_SAMPLE
    score = round(max(0.0, min(100.0, raw * (taken / MIN_SAMPLE) if provisional else raw)), 1)
    label = 'High' if score >= 70 else 'Moderate' if score >= 45 else 'Low' if score >= 20 else 'Very low'
    if provisional:
        label += ' (provisional)'
    return {'score': score, 'label': label, 'sample': taken, 'provisional': provisional,
            'basis': f"{overall['wins']} wins in {taken} trades"
                     f"{f', only {taken} of {MIN_SAMPLE} results needed for a firm read' if provisional else ''}"}


def plans(overall: dict, pats: dict, calib: list[dict], block_rates: list[dict]) -> list[str]:
    """Plain statements of what the win rates suggest doing next, to grow gains and cut losses."""
    out = []
    for row in pats['collapse_risk']:
        if row['group'] == 'High' and row['taken'] >= 5 and (row['win_rate'] or 0) < 0.4:
            out.append(f"High collapse-risk picks won only {row['win_rate']:.0%} of the time ({row['taken']} trades): "
                       "raise their day trade penalty or drop them from the list.")
    for row in pats['warning']:
        if row['group'] == 'had a warning' and row['taken'] >= 5 and (row['win_rate'] or 0) < 0.4:
            out.append(f"Picks with a warning won {row['win_rate']:.0%}: treat a warning as a reason to skip, "
                       "not just to size down.")
    for row in pats['weekend']:
        if row['group'] == 'weekend' and row['taken'] >= 5 and (row['win_rate'] or 0) < 0.4:
            out.append(f"Weekend trades won {row['win_rate']:.0%} ({row['taken']} trades): keep weekend size small "
                       "or skip weekends.")
    usable = [b for b in block_rates if b['taken'] >= 5 and b['win_rate'] is not None]
    if len(usable) >= 2:
        best, worst = max(usable, key=lambda b: b['win_rate']), min(usable, key=lambda b: b['win_rate'])
        if best['win_rate'] > worst['win_rate']:
            out.append(f"The {best['group']} block is the strongest at {best['win_rate']:.0%} ({best['taken']} trades) "
                       f"and {worst['group']} the weakest at {worst['win_rate']:.0%}: favor entries in "
                       f"{best['group']} hours.")
    for b in usable:
        if (b['peak_taken'] or 0) >= 5 and (b['off_taken'] or 0) >= 5 and b['peak_win_rate'] is not None \
                and b['off_win_rate'] is not None and b['off_win_rate'] > b['peak_win_rate'] + 0.1:
            out.append(f"In the {b['group']} block, trades outside peak hours won more ({b['off_win_rate']:.0%}) "
                       f"than inside them ({b['peak_win_rate']:.0%}): the peak-hours entry rule may be too strict there.")
    if calib and calib[-1]['win_rate'] is not None and calib[0]['win_rate'] is not None \
            and calib[-1]['win_rate'] <= calib[0]['win_rate'] and overall['taken'] >= MIN_SAMPLE:
        out.append("A higher day trade score did not win more often: the score needs re-weighting.")
    if overall['taken'] >= 5 and (overall['avg_loss'] or 0) < -0.03:
        out.append(f"The average loss is {overall['avg_loss']:.1%}: tighten the stop or lean more on Scale-in "
                   "entries on the lower-conviction picks.")
    if not out:
        out.append("Keep collecting results: no pattern is strong enough yet to change the rules.")
    return out


def build(validation_dir: Path, lookback_days: int = 0) -> dict:
    """The whole confidence model from the learning databases in validation_dir."""
    from .validate import BLOCKS_DB, LEARNING_DB
    records = load_records(validation_dir / LEARNING_DB, lookback_days)
    block_rates = blocks(load_records(validation_dir / BLOCKS_DB, lookback_days))
    overall = _rate(records)
    calib = calibration(records)
    pats = patterns(records)
    days = sorted({r.get('trading_day') for r in records if r.get('trading_day')})
    return {'overall': overall, 'confidence': confidence_level(overall, calib), 'calibration': calib,
            'patterns': pats, 'blocks': block_rates, 'plans': plans(overall, pats, calib, block_rates),
            'days': len(days), 'first_day': days[0] if days else None, 'last_day': days[-1] if days else None,
            'records': len(records), 'lookback_days': lookback_days}
