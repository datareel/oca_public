# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Similar setups (owner 11/23: "For every trade setup need to look at the learning DB for similar setups"). Before
each entry the trader looks up how setups like this one ended, oca_prod's similar.h twin:

    the setup      score band (Day_Trade_Score by tens), Collapse_Risk, Entry_Style, Daily_Trend, Intraday_Trend,
                   Market_Character (entry_gates.py: bot / panic / fomo / normal), the market regime state, the time block (Asia 0-4, Europe 4-9, US 9-16, US evening 16-20,
                   Asia evening 20-24 ET)
    the history    every closed trade of the mode's past ledgers (the entry_mode reads, the coin's net after fees
                   over its cost) and every entered validation record (screeners/cip/validation/learning.jsonl:
                   its features, net_pct); the regime of each day from var/oca_market/regime_history.jsonl
    similar        at least 3 features known on both sides and 75% or more of them equal

The trader writes one `similar_setups` ledger line per coin and day (n, wins, avg_net_pct). Setting similar_gate:
record (default) / block (refuse when similar_min_n or more similar setups lost on average) / off; live keeps record.
Patterns, not predictions.
"""

from __future__ import annotations

import json
from pathlib import Path

from .ledger import Ledger

BLOCKS = (('Asia', 0, 4), ('Europe', 4, 9), ('US', 9, 16), ('US evening', 16, 20), ('Asia evening', 20, 24))
FEATURES = ('score_band', 'collapse_risk', 'entry_style', 'daily_trend', 'intraday_trend', 'character', 'regime',
            'block')
MIN_COMPARED = 3
MIN_SHARE = 0.75


def block_of(hour):
    if hour is None:
        return None
    for name, a, b in BLOCKS:
        if a <= hour < b:
            return name
    return None


def _text(v):
    return v if isinstance(v, str) and v else None


def score_band(v):
    if isinstance(v, bool) or not isinstance(v, (int, float)) or v != v:
        return None
    return str(int(v // 10 * 10))


def features(row: dict, regime, hour) -> dict:
    """The setup's features from a plan row or an entry_mode `reads` dict (None = unknown)."""
    return {'score_band': score_band(row.get('Day_Trade_Score')), 'collapse_risk': _text(row.get('Collapse_Risk')),
            'entry_style': _text(row.get('Entry_Style')), 'daily_trend': _text(row.get('Daily_Trend')),
            'intraday_trend': _text(row.get('Intraday_Trend')), 'character': _text(row.get('Market_Character')),
            'regime': _text(regime), 'block': block_of(hour)}


def regime_days(history_path) -> list:
    """[(last_date, state)] of regime_history.jsonl in file order ([] when missing)."""
    out = []
    try:
        lines = Path(history_path).read_text().splitlines()
    except (OSError, TypeError):
        return out
    for line in lines:
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if isinstance(r, dict) and isinstance(r.get('last_date'), str) and isinstance(r.get('state'), str):
            out.append((r['last_date'], r['state']))
    return out


def regime_on(day: str, days: list):
    best = None
    for d, s in days:
        if d <= day:
            best = s
    return best


def _hour(t):
    try:
        return int(str(t)[11:13])
    except ValueError:
        return None


def history(mode_dir, today: str, learning_file, regime_history) -> list:
    """Closed trades of the past ledgers in mode_dir (days before today) and the entered validation records."""
    days = regime_days(regime_history)
    out = []
    mdir = Path(mode_dir)
    files = sorted(p for p in mdir.glob('*.jsonl') if len(p.stem) == 10 and p.stem[4] == '-' and p.stem < today) \
        if mdir.is_dir() else []
    for f in files:
        led = Ledger(f)
        st = led.state()
        seen = set()
        for r in led.records:
            if r.get('event') != 'entry_mode' or r.get('product') in seen:
                continue
            seen.add(r.get('product'))
            h = st.holdings.get(r.get('product'))
            if h is None or h.bought <= 0 or h.qty != 0 or not h.cost:
                continue
            out.append({'source': 'trade', 'day': f.stem, 'product': r.get('product'),
                        'features': features(r.get('reads') or {}, regime_on(f.stem, days), _hour(r.get('time'))),
                        'net_pct': h.realized / h.cost})
    try:
        lines = Path(learning_file).read_text().splitlines()
    except (OSError, TypeError):
        lines = []
    for line in lines:
        try:
            r = json.loads(line)
        except ValueError:
            continue
        if not isinstance(r, dict) or r.get('entered') is not True or not isinstance(r.get('net_pct'), (int, float)):
            continue
        day = str(r.get('trading_day') or '')
        if not day or day >= today:
            continue
        out.append({'source': 'validation', 'day': day, 'product': r.get('product'),
                    'features': features(r.get('features') or {}, regime_on(day, days), None),
                    'net_pct': float(r['net_pct'])})
    return out


def similar(f: dict, other: dict) -> bool:
    compared = same = 0
    for k in FEATURES:
        if f.get(k) is None or other.get(k) is None:
            continue
        compared += 1
        same += f[k] == other[k]
    return compared >= MIN_COMPARED and same >= MIN_SHARE * compared


def conditions(regime, fear_greed, character, news: int, s: dict) -> dict:
    """The setup's context scored (owner 11/23-24; oca_prod similar.h): regime winter / bear -2, correction -1;
    Fear & Greed 20 or under / 80 or over -1; character panic -2, fomo -1; news on the coin -2, market wide -1;
    3+ similar setups lost -1 / won +1. size_factor: score >= 0 1.0, -1..-2 0.5, else 0.0. Recorded, never acting."""
    r = -2 if regime in ('winter', 'bear') else -1 if regime == 'correction' else 0
    fg = -1 if isinstance(fear_greed, int) and not isinstance(fear_greed, bool) and fear_greed >= 0 \
        and (fear_greed <= 20 or fear_greed >= 80) else 0
    ch = -2 if character == 'panic' else -1 if character == 'fomo' else 0
    nw = -2 if news == 2 else -1 if news == 1 else 0
    avg = s.get('avg_net_pct')
    sm = (-1 if avg < 0 else 1 if avg > 0 else 0) if s.get('n', 0) >= 3 and avg is not None else 0
    score = r + fg + ch + nw + sm
    return {'score': score, 'size_factor': 1.0 if score >= 0 else 0.5 if score >= -2 else 0.0, 'regime': r,
            'fear_greed': fg, 'character': ch, 'news': nw, 'similar': sm}


def summarize(f: dict, hist: list) -> dict:
    nets = [h['net_pct'] for h in hist if similar(f, h['features'])]
    wins = sum(1 for x in nets if x > 0)
    avg = round(sum(nets) / len(nets), 4) if nets else None
    return {'n': len(nets), 'wins': wins, 'avg_net_pct': avg}
