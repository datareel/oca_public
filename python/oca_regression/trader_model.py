# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Trader regression: what the trader's own record says about its rules (entry modes, exit modes, weekends, hours),
from the ledgers of a mode (trading/coinbase/<mode>/*.jsonl). It measures and reports; the trade settings change
only by hand (a dev core first). Shrunk like the CIP fit: a handful of trades says little.
"""

from __future__ import annotations

import datetime
from pathlib import Path

from .store import finding, mean, shrink, stamp_now

K = 20.0
WIN = 0.002


def _group(trades, key):
    out = {}
    for t in trades:
        out.setdefault(key(t), []).append(t)
    return out


def _stats(ts):
    nets = [t.get('Net') for t in ts if t.get('Net') is not None]
    pcts = [t.get('Net_Pct') for t in ts if t.get('Net_Pct') is not None]
    return {'trades': len(ts), 'net': round(sum(nets), 2) if nets else 0.0,
            'avg_net_pct': mean(pcts), 'win_rate': mean([1.0 if (p or 0) > WIN else 0.0 for p in pcts]),
            'weight': round(shrink(len(ts), K), 3)}


def fit(data_dir, mode='virtual', now=None) -> dict:
    from oca_trader.report import collect
    mode_dir = Path(data_dir) / 'trading' / 'coinbase' / mode
    trades, days = collect(mode_dir, datetime.date.today())
    closed = [t for t in trades if t.get('Result') != 'Open']
    entry = lambda t: (t.get('Entry') or '').split(' ')[0].split('(')[0].strip() or 'unknown'   # noqa: E731
    by = {'exit_mode': {k: _stats(v) for k, v in _group(closed, lambda t: t.get('Exit_Mode') or 'unknown').items()},
          'entry_mode': {k: _stats(v) for k, v in _group(closed, entry).items()},
          'weekend': {k: _stats(v) for k, v in _group(
              closed, lambda t: 'weekend' if datetime.date.fromisoformat(t['Day']).weekday() >= 5 else 'weekday')
              .items()}}
    out = []
    for dim, groups in by.items():
        for name, s in groups.items():
            if s['trades'] < 3:
                continue
            sev = 'high' if (s['avg_net_pct'] or 0) < -0.01 else 'medium' if (s['avg_net_pct'] or 0) < 0 else 'low'
            out.append(finding(sev, 'Trader %s' % dim.replace('_', ' '),
                               '%s %s: %d trades, %.0f%% won, %+.2f%% a trade, net %+.2f (weight %.2f).' % (
                                   dim.replace('_', ' '), name, s['trades'], 100 * (s['win_rate'] or 0),
                                   100 * (s['avg_net_pct'] or 0), s['net'], s['weight'])))
    if not closed:
        out.append(finding('info', 'Trader', 'No closed %s trades yet.' % mode))
    return {'generated': stamp_now(now), 'mode': mode,
            'inputs': {'trades': len(closed), 'days': len(days)}, 'groups': by, 'findings': out}
