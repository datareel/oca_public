# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
CIP regression: how far the day trade picks miss, by the day's time blocks, and the corrections that close the gap.

Inputs (written by the CIP validation, nothing new to collect):
  screeners/cip/validation/learning.jsonl          each pick replayed as the trader trades it: features, score,
                                                   entered, targets hit, stopped, net result
  screeners/cip/validation/learning_blocks.jsonl   each pick's block trades (Asia, Europe, US, US evening, Asia evening)

What it fits:
  list         score bias (the win rate the picks had against the win rate their scores promise, score / 100),
               a ridge regression of the miss on the standardized features (relative volume, hourly range, typical
               runup, gain to the peak target, reward / risk, the 24 hour change, the spread, warnings, high collapse
               risk, inside the peak window, weekend), and the level factors (buy, target 1, stop)
  blocks       per block: the score offset from the block trades' average result, its entry and stop rates
Every measured error is shrunk by n / (n + 20); score corrections are capped at -12 / +5 points in all, each feature
at 4 points, the level factors to 0.70-1.15 (buy), 0.80-1.15 (targets), 0.90-1.20 (stop). Rules based: it measures
how a repeating setup misses, it never forecasts a price.
"""

from __future__ import annotations

import datetime
import json
import math
from pathlib import Path

from .store import clamp, finding, mean, num, ridge, shrink, stamp_now

WIN = 0.002
K = 20.0
LOOKBACK_DAYS = 30
MIN_FEATURE_PICKS = 30
CAPS = {'score_down': -10.0, 'score_up': 5.0, 'feature_each': 4.0, 'feature_total': 8.0, 'total': 12.0, 'total_up': 5.0,
        'dip': (0.70, 1.15), 'target': (0.80, 1.15), 'stop': (0.90, 1.20), 'block_down': -6.0, 'block_up': 3.0}
NO_ENTRY_TARGET, T1_TARGET, STOP_TARGET = 0.35, 0.55, 0.25
BLOCKS = ('Asia', 'Europe', 'US', 'US evening', 'Asia evening')

FEATURES = (
    ('RVOL', lambda f: math.log1p(max(num(f.get('RVOL')) or 0.0, 0.0))),
    ('ATR_Pct', lambda f: num(f.get('ATR_Pct'))),
    ('Runup_P70', lambda f: num(f.get('Runup_P70'))),
    ('Gain_To_Peak_Pct', lambda f: num(f.get('Gain_To_Peak_Pct'))),
    ('Reward_Risk', lambda f: num(f.get('Reward_Risk'))),
    ('Change_24h', lambda f: num(f.get('Change_24h'))),
    ('Spread_Pct', lambda f: num(f.get('Spread_Pct'))),
    ('Warning_Count', lambda f: num(f.get('Warning_Count'))),
    ('High_Collapse_Risk', lambda f: 1.0 if f.get('Collapse_Risk') == 'High' else 0.0),
    ('In_Peak', lambda f: 1.0 if f.get('Peak_State') == 'in' else 0.0),
    ('Weekend', lambda f: 1.0 if f.get('Weekend') in (True, 'True', 'true', 1) else 0.0),
)
FEATURE_WORDS = {'RVOL': 'relative volume', 'ATR_Pct': 'hourly range (ATR %)', 'Runup_P70': 'typical runup',
                 'Gain_To_Peak_Pct': 'gain to the peak target', 'Reward_Risk': 'reward / risk',
                 'Change_24h': '24 hour change', 'Spread_Pct': 'spread', 'Warning_Count': 'warnings',
                 'High_Collapse_Risk': 'high collapse risk', 'In_Peak': 'starting inside the peak window',
                 'Weekend': 'weekend days'}


def _load(path: Path, days=None, lookback=LOOKBACK_DAYS, until=None) -> list[dict]:
    if not path.exists():
        return []
    out = []
    for line in path.read_text(encoding='utf-8').splitlines():
        try:
            out.append(json.loads(line))
        except ValueError:
            continue
    if until:
        out = [r for r in out if str(r.get('trading_day')) <= until]
    keep = set(days) if days is not None else set(sorted({r.get('trading_day') for r in out
                                                          if r.get('trading_day')}, reverse=True)[:lookback])
    return [r for r in out if r.get('trading_day') in keep]


def raw_score(r: dict):
    f = r.get('features') or {}
    s = num(r.get('predicted_score')) if r.get('predicted_score') is not None else num(f.get('Day_Trade_Score'))
    return None if s is None else s - (num(f.get('Regression_Adj')) or 0.0)


def level_factors(picks: list[dict]) -> dict:
    entered = [p for p in picks if p.get('entered')]
    n_pick, n_ent = len(picks), len(entered)
    no_entry = 1 - n_ent / n_pick if n_pick else None
    t1 = sum(1 for p in entered if (p.get('targets_hit') or 0) >= 1) / n_ent if n_ent else None
    stopped = sum(1 for p in entered if p.get('stopped')) / n_ent if n_ent else None
    wp, we = shrink(n_pick, K), shrink(n_ent, K)
    dip = clamp(1 - wp * (no_entry - NO_ENTRY_TARGET) * 0.8, *CAPS['dip']) if no_entry is not None else 1.0
    target = clamp(1 + we * (t1 - T1_TARGET) * 0.6, *CAPS['target']) if t1 is not None else 1.0
    stop = clamp(1 + we * (stopped - STOP_TARGET) * 0.6, *CAPS['stop']) if stopped is not None else 1.0
    return {'n_picks': n_pick, 'n_entered': n_ent, 'no_entry_rate': no_entry, 't1_rate': t1, 'stop_rate': stopped,
            'dip_factor': round(dip, 4), 'target_factor': round(target, 4), 'stop_factor': round(stop, 4)}


def fit_list(records: list[dict]) -> dict:
    picks = [{'entered': bool(r.get('entered')), 'targets_hit': r.get('targets_hit') or 0,
              'stopped': bool(r.get('stopped')), 'net_pct': num(r.get('net_pct')), 'raw': raw_score(r),
              'features': r.get('features') or {}} for r in records]
    out = level_factors(picks)
    entered = [p for p in picks if p['entered'] and p['net_pct'] is not None and p['raw'] is not None]
    n = len(entered)
    wins = [1.0 if p['net_pct'] > WIN else 0.0 for p in entered]
    win_rate, promised = mean(wins), mean([p['raw'] / 100 for p in entered])
    offset = clamp(100 * shrink(n, K) * (win_rate - promised) * 0.5, CAPS['score_down'], CAPS['score_up']) if n else 0.0
    out.update(win_rate=win_rate, promised_win_rate=promised, avg_net_pct=mean([p['net_pct'] for p in entered]),
               score_offset=round(offset, 2), features={}, features_active=False)
    if n >= 3:
        cols = []
        for name, read in FEATURES:
            vals = [read(p['features']) for p in entered]
            known = [v for v in vals if v is not None]
            mu = mean(known) or 0.0
            sd = math.sqrt(mean([(v - mu) ** 2 for v in known]) or 0.0) if known else 0.0
            cols.append((name, [mu if v is None else v for v in vals], mu, sd))
        cols = [c for c in cols if c[3] > 1e-9]
        if cols:
            X = [[(c[1][i] - c[2]) / c[3] for c in cols] for i in range(n)]
            resid = [w - p['raw'] / 100 for w, p in zip(wins, entered)]
            rm = mean(resid) or 0.0
            beta = ridge(X, [r - rm for r in resid], lam=20.0 + 0.5 * n)
            use = n >= MIN_FEATURE_PICKS
            for (name, _, mu, sd), b in zip(cols, beta):
                pts = clamp(100 * 0.5 * b, -CAPS['feature_each'], CAPS['feature_each']) if use else 0.0
                out['features'][name] = {'mean': round(mu, 6), 'sd': round(sd, 6), 'coef': round(b, 5),
                                         'points_per_sd': round(pts, 3)}
            out['features_active'] = use
    return out


def fit_blocks(records: list[dict]) -> dict:
    out = {}
    for block in BLOCKS:
        rows = [r for r in records if r.get('block') == block]
        entered = [r for r in rows if r.get('entered') and num(r.get('net_pct')) is not None]
        n = len(entered)
        avg = mean([num(r['net_pct']) for r in entered])
        offset = clamp(shrink(n, K) * avg * 250, CAPS['block_down'], CAPS['block_up']) if n else 0.0
        out[block] = {'n': len(rows), 'n_entered': n, 'entry_rate': n / len(rows) if rows else None,
                      'win_rate': mean([1.0 if num(r['net_pct']) > WIN else 0.0 for r in entered]),
                      'stop_rate': mean([1.0 if r.get('stopped') else 0.0 for r in entered]),
                      'in_peak_avg': mean([num(r['net_pct']) for r in entered if r.get('in_peak')]),
                      'off_peak_avg': mean([num(r['net_pct']) for r in entered if not r.get('in_peak')]),
                      'avg_net_pct': avg, 'score_offset': round(offset, 2)}
    return out


def findings(lst: dict, blocks: dict) -> list[dict]:
    out = []
    if not lst.get('n_picks'):
        return [finding('info', 'CIP', 'No validated picks yet: no corrections.')]
    if lst.get('win_rate') is not None and lst.get('promised_win_rate') is not None:
        gap = lst['win_rate'] - lst['promised_win_rate']
        sev = 'high' if gap < -0.15 else 'medium' if gap < -0.05 else 'low'
        out.append(finding(sev, 'CIP list', "Picks won %.0f%% against the %.0f%% their scores promise (%d entered): "
                           "scores %s %.1f points." % (100 * lst['win_rate'], 100 * lst['promised_win_rate'],
                                                       lst['n_entered'], 'lowered' if lst['score_offset'] < 0
                                                       else 'raised', abs(lst['score_offset'])), gap=round(gap, 4)))
    if lst.get('no_entry_rate') is not None and lst['no_entry_rate'] > NO_ENTRY_TARGET + 0.1:
        out.append(finding('medium', 'CIP list', "%.0f%% of the picks never dipped to the buy: buys moved %.0f%% "
                           "closer to the price." % (100 * lst['no_entry_rate'], 100 * (1 - lst['dip_factor']))))
    if lst.get('t1_rate') is not None and abs(lst['t1_rate'] - T1_TARGET) > 0.15:
        out.append(finding('medium', 'CIP list', "Target 1 was hit on %.0f%% of the entered picks: targets x%.2f of "
                           "their distance." % (100 * lst['t1_rate'], lst['target_factor'])))
    if lst.get('stop_rate') is not None and lst['stop_rate'] > STOP_TARGET + 0.15:
        out.append(finding('medium', 'CIP list', "The stop was hit on %.0f%% of the entered picks: stops x%.2f of "
                           "their distance." % (100 * lst['stop_rate'], lst['stop_factor'])))
    feats = sorted(((n, f['points_per_sd']) for n, f in (lst.get('features') or {}).items() if f.get('points_per_sd')),
                   key=lambda x: x[1])
    for name, pts in feats[:2]:
        if pts < -1:
            out.append(finding('medium', 'CIP list', "Picks with more %s did worse than their scores: %.1f points per "
                               "standard deviation." % (FEATURE_WORDS[name], pts)))
    if feats and feats[-1][1] > 1:
        out.append(finding('low', 'CIP list', "Picks with more %s did better than their scores: +%.1f points per "
                           "standard deviation." % (FEATURE_WORDS[feats[-1][0]], feats[-1][1])))
    if lst.get('features') and not lst.get('features_active'):
        out.append(finding('info', 'CIP list', "Feature corrections wait for %d entered picks (%d so far)."
                           % (MIN_FEATURE_PICKS, lst['n_entered'])))
    for block, b in blocks.items():
        if not b['n_entered']:
            continue
        sev = 'high' if (b['avg_net_pct'] or 0) < -0.01 else 'medium' if (b['avg_net_pct'] or 0) < 0 else 'low'
        out.append(finding(sev, 'CIP %s block' % block, "%s block trades averaged %+.1f%% (%d entered, %.0f%% won): "
                           "block scores %+.1f points." % (block, 100 * (b['avg_net_pct'] or 0), b['n_entered'],
                                                           100 * (b['win_rate'] or 0), b['score_offset'])))
    return out


def fit(data_dir, now=None, until=None, lookback=LOOKBACK_DAYS) -> dict:
    v = Path(data_dir) / 'screeners' / 'cip' / 'validation'
    records = _load(v / 'learning.jsonl', lookback=lookback, until=until)
    days = sorted({r['trading_day'] for r in records})
    blocks = _load(v / 'learning_blocks.jsonl', days=days)
    lst, blk = fit_list(records), fit_blocks(blocks)
    return {'generated': stamp_now(now), 'caps': CAPS,
            'inputs': {'picks': len(records), 'days': len(days), 'first_day': days[0] if days else None,
                       'last_day': days[-1] if days else None, 'block_trades': len(blocks)},
            'list': lst, 'blocks': blk, 'findings': findings(lst, blk)}


def inputs(data_dir) -> list[Path]:
    v = Path(data_dir) / 'screeners' / 'cip' / 'validation'
    return [v / 'learning.jsonl', v / 'learning_blocks.jsonl']
