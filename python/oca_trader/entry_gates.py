# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Entry gates measured before they act (owner 11/19: proceed with the best recommendations; the gate records only for a
week and never blocks without the owner's OK).

downtrend: "no buys in a downtrend". The 11/15-11/18 loss review (oca_trader/loss_review.py) found every paper loss
was a scale-in buy under VWAP and EMA20 with the Parabolic SAR pointing down, mostly held to the flatten without
reaching Target 1 (OSA's VWAP entry discipline: buy the reclaim, not the fall). On the trader's recent 5 minute bars
(the last 3 hours the cycle loads):

    flagged when  last price < VWAP of the bars  and  last price < EMA20  and  the SAR trend is down

Setting downtrend_gate (trade_settings.json): 'record' (default: a `gate_flag` ledger line, the entry goes ahead),
'block' (the entry is refused with the reason; only with the owner's OK), 'off'. The loss review and the journal count
the flagged entries and how they ended, so the week of records shows what blocking would have saved or missed.

regime: "no new longs in a bear market" (owner 11/23, after the 11/19-11/23 losses: BTC -25% and 74 of 80 coins
down over the month; every long setup lost in replay, even with no fees). Reads the market regime file
($OCAvar/oca_market/regime.json, oca_market/regime.py): flagged when its state (the override when one is set) is
bear or winter (regime v2, 11/24). A missing or unreadable file flags nothing. Setting regime_gate: record (default) / block / off, like
downtrend_gate; live keeps the default. Futures shorts never read it.
"""

from __future__ import annotations

import json

import pandas as pd

MODES = ('record', 'block', 'off')


def market_character(bars: pd.DataFrame | None):
    """Who is moving the coin on its recent 5 minute bars (owner 11/23): 'panic', 'fomo', 'bot', 'normal', or None
    (oca_prod entry_gates.h market_character, the same rules)."""
    if bars is None or len(bars) < 12 or any(c not in bars for c in ('Open', 'High', 'Low', 'Close', 'Volume')):
        return None
    rng = bars['High'] - bars['Low']
    tp = (bars['High'] + bars['Low'] + bars['Close']) / 3
    atr, vall, vs = rng.mean(), bars['Volume'].mean(), bars['Volume'].sum()
    if not atr > 0 or not vall > 0 or not vs > 0:
        return None
    rvol = bars['Volume'].iloc[-3:].mean() / vall
    vwap = (tp * bars['Volume']).sum() / vs
    dist = (float(bars['Close'].iloc[-1]) - vwap) / atr
    run = 0
    for o, c in zip(reversed(bars['Open'].tolist()), reversed(bars['Close'].tolist())):
        k = 1 if c > o else -1 if c < o else 0
        if k == 0 or (run != 0 and (k > 0) != (run > 0)):
            break
        run += k
    if run <= -3 and rvol >= 2.5 and dist <= -2:
        return 'panic'
    if run >= 3 and rvol >= 2.5 and dist >= 2:
        return 'fomo'
    calm = all(x <= 1.5 * atr for x in rng.iloc[-12:].tolist())
    if rvol <= 1.2 and abs(dist) <= 0.5 and calm:
        return 'bot'
    return 'normal'


def breaking_news(path, product) -> dict | None:
    """{'reason', 'title', 'source', 'time', 'market_wide'} for the newest bearish headline of oca_news breaking.json
    (the strong headlines of the last 2 hours) that names the coin or is market wide, else None (owner 11/23; oca_prod
    entry_gates.h). Setting news_gate: record (default) / block / off; live keeps record."""
    if not path:
        return None
    try:
        with open(path, encoding='utf-8') as f:
            doc = json.load(f)
    except (OSError, ValueError):
        return None
    items = doc.get('items') if isinstance(doc, dict) else None
    if not isinstance(items, list):
        return None
    for it in reversed(items):
        if not isinstance(it, dict) or it.get('tone') != 'bearish':
            continue
        prods = it.get('products')
        mine = isinstance(prods, list) and product in prods
        if not mine and not it.get('market_wide'):
            continue
        title, source = str(it.get('title') or ''), str(it.get('source') or '')
        return {'reason': '%s%s (%s)' % ('breaking news on the coin: ' if mine else 'breaking market news: ', title, source),
                'title': title, 'source': source, 'time': str(it.get('time') or ''), 'market_wide': not mine}
    return None


EXIT_TAGS = ('hack', 'delisting', 'insolvency')


def news_exits(path, held) -> list:
    """The breaking.json items (the strong headlines of the last 2 hours, oca_news) that make a held coin a sell
    (news_exit, the 12/23 simulator night: a DOGE hack ALERT came at 23:02, the stop gapped 3.2% under at 23:10):
    bearish, weight 3, a hack / delisting / insolvency tag, naming a coin in `held`. [(product, item)], oldest first."""
    if not path or not held:
        return []
    try:
        with open(path, encoding='utf-8') as f:
            doc = json.load(f)
    except (OSError, ValueError):
        return []
    items = doc.get('items') if isinstance(doc, dict) else None
    out = []
    for it in items if isinstance(items, list) else []:
        if not isinstance(it, dict) or it.get('tone') != 'bearish':
            continue
        w, tags, prods = it.get('weight'), it.get('tags'), it.get('products')
        if isinstance(w, bool) or not isinstance(w, (int, float)) or w < 3 or not isinstance(tags, list) \
                or not any(t in EXIT_TAGS for t in tags) or not isinstance(prods, list):
            continue
        for p in prods:
            if p in held:
                out.append((p, it))
    return out


def regime_fear_greed(path):
    """The regime file's Fear & Greed value (-1 when missing; oca_prod entry_gates.h)."""
    if not path:
        return -1
    try:
        with open(path, encoding='utf-8') as f:
            r = json.load(f)
    except (OSError, ValueError):
        return -1
    fg = r.get('fear_greed') if isinstance(r, dict) else None
    return fg if isinstance(fg, int) and not isinstance(fg, bool) else -1


def regime_state(path):
    """The regime file's state ('' when missing or unreadable): picks the settings overlay (oca_prod entry_gates.h)."""
    if not path:
        return ''
    try:
        with open(path, encoding='utf-8') as f:
            r = json.load(f)
    except (OSError, ValueError):
        return ''
    st = r.get('state') if isinstance(r, dict) else None
    return st if isinstance(st, str) else ''


def bear_regime(path) -> dict | None:
    """{'reason', 'state', 'drawdown_pct'} when the regime file says bear, else None (oca_prod entry_gates.h)."""
    if not path:
        return None
    try:
        with open(path, encoding='utf-8') as f:
            r = json.load(f)
    except (OSError, ValueError):
        return None
    if not isinstance(r, dict) or r.get('state') not in ('bear', 'winter'):
        return None
    d = r.get('drawdown_pct')
    d = float(d) if isinstance(d, (int, float)) and not isinstance(d, bool) else 0.0
    st = r['state']
    return {'reason': '%s: BTC %.1f%% under its high, no new longs' % ('crypto winter' if st == 'winter' else
                                                                         'bear market regime', d),
            'state': st, 'drawdown_pct': round(d, 2)}


def _psar_trend(b: pd.DataFrame):
    from .loss_review import _psar
    return _psar(b)[1]


def downtrend(bars: pd.DataFrame) -> dict | None:
    """{'reason', 'price', 'vwap', 'ema20', 'sar'} when the coin is in a downtrend on its 5 minute bars, else None
    (also None with fewer than 20 bars: no call without the data)."""
    if bars is None or len(bars) < 20 or not {'High', 'Low', 'Close', 'Volume'} <= set(bars.columns):
        return None
    c = bars['Close'].astype(float)
    v = bars['Volume'].astype(float)
    tp = (bars['High'].astype(float) + bars['Low'].astype(float) + c) / 3
    if v.sum() <= 0:
        return None
    vwap = float((tp * v).sum() / v.sum())
    ema20 = float(c.ewm(span=20, adjust=False).mean().iloc[-1])
    sar = _psar_trend(bars.astype({'High': float, 'Low': float}))
    price = float(c.iloc[-1])
    if price < vwap and price < ema20 and sar == 'down':
        return {'reason': 'downtrend: %.6g under VWAP %.6g and EMA20 %.6g, SAR down' % (price, vwap, ema20),
                'price': price, 'vwap': round(vwap, 10), 'ema20': round(ema20, 10), 'sar': sar}
    return None


def study(mode_dir, days=None) -> dict:
    """How the flagged entries ended: {'flagged', 'losses', 'wins', 'open', 'net', 'unflagged_net', 'rows'} over the
    ledgers in mode_dir (days: only these YYYY-MM-DD). Blocking would have skipped the flagged trades' net."""
    import datetime
    from pathlib import Path
    from .ledger import Ledger
    from .report import day_trades
    out = {'flagged': 0, 'wins': 0, 'losses': 0, 'open': 0, 'net': 0.0, 'unflagged_net': 0.0, 'rows': []}
    for path in sorted(Path(mode_dir).glob('*.jsonl')):
        if days and path.stem not in days:
            continue
        try:
            day = datetime.date.fromisoformat(path.stem)
        except ValueError:
            continue
        led = Ledger(path)
        flagged = {r['product'] for r in led.records if r.get('event') == 'gate_flag' and r.get('gate') == 'downtrend'}
        trades, _ = day_trades(day, led, None)
        for t in trades:
            if t['Product'] in flagged:
                out['flagged'] += 1
                out[{'Win': 'wins', 'Loss': 'losses'}.get(t['Result'], 'open')] += 1
                out['net'] += t['Net']
                out['rows'].append((str(day), t['Product'], t['Result'], t['Net']))
            else:
                out['unflagged_net'] += t['Net']
    out['net'], out['unflagged_net'] = round(out['net'], 2), round(out['unflagged_net'], 2)
    return out


def main(argv=None) -> int:
    import argparse
    from .cli import default_data_dir
    from .settings import TradePaths
    p = argparse.ArgumentParser(prog='python3 -m oca_trader.entry_gates')
    p.add_argument('cmd', choices=['study', 'backtest'])
    p.add_argument('--mode', default='virtual')
    p.add_argument('--ledgers', default=None, help='backtest: a folder of day ledgers (read only)')
    args = p.parse_args(argv)
    tp = TradePaths(default_data_dir())
    if args.cmd == 'backtest':
        from oca_apis.providers import registry
        from oca_market.bars import BarStore
        bs = BarStore(registry.MarketData())
        r = backtest(args.ledgers or tp.mode_dir(args.mode),
                     lambda pid, a, b: bs.candles(pid, 'FIVE_MINUTE', a.to_pydatetime(), b.to_pydatetime()))
        for row in r['rows']:
            print('%s %-12s %-7s %-5s %10.2f %s' % (row[0], row[1], 'FLAGGED' if row[2] else '-', row[3], row[4],
                                                    row[5]))
        f, c = r['flagged'], r['clear']
        print('flagged at the entry decision: %d trades (%d won, %d lost) net %.2f; the others: %d trades (%d won, '
              '%d lost) net %.2f. Blocking would have changed the net by %+.2f (before freed slots).' % (
                  f['n'], f['wins'], f['losses'], f['net'], c['n'], c['wins'], c['losses'], c['net'], -f['net']))
        return 0
    s = study(tp.mode_dir(args.mode))
    for r in s['rows']:
        print('%s %-12s %-5s %10.2f' % r)
    print('downtrend gate: %d flagged trades (%d won, %d lost, %d open), net %.2f; the other trades net %.2f. '
          'Blocking would have skipped %.2f.' % (s['flagged'], s['wins'], s['losses'], s['open'], s['net'],
                                                 s['unflagged_net'], s['net']))
    return 0


if __name__ == '__main__':
    import sys
    sys.exit(main())


def backtest(mode_dir, bars, days=None) -> dict:
    """The downtrend gate replayed on past ledgers (read only): for every entry the trader made (entry_mode), the
    gate's call on the 3 hours of 5 minute bars closed at that moment, and how the trade ended.
    bars(product, start, end) -> CANDLE rows. Returns {'rows': [(day, product, flagged, result, net)], 'flagged': {...},
    'clear': {...}} with n / wins / losses / net per side."""
    import datetime
    from pathlib import Path
    from .ledger import Ledger
    from .loss_review import _et, frame
    from .report import day_trades
    out = {'rows': [], 'flagged': {'n': 0, 'wins': 0, 'losses': 0, 'net': 0.0},
           'clear': {'n': 0, 'wins': 0, 'losses': 0, 'net': 0.0}}
    for path in sorted(Path(mode_dir).glob('*.jsonl')):
        try:
            day = datetime.date.fromisoformat(path.stem)
        except ValueError:
            continue
        if days and path.stem not in days:
            continue
        led = Ledger(path)
        trades = {t['Product']: t for t in day_trades(day, led, None)[0]}
        seen = set()
        for r in led.records:
            if r.get('event') != 'entry_mode' or r.get('product') in seen:
                continue
            pid = r['product']
            seen.add(pid)
            t = trades.get(pid)
            if t is None:                       # the entry never filled: no trade to judge
                continue
            at = _et(r['time'])
            df = frame(bars(pid, at - pd.Timedelta(hours=3), at))
            df = df[df.index + pd.Timedelta(minutes=5) <= at]
            flag = downtrend(df)
            side = out['flagged' if flag else 'clear']
            side['n'] += 1
            side['net'] = round(side['net'] + t['Net'], 2)
            if t['Result'] == 'Win':
                side['wins'] += 1
            elif t['Result'] == 'Loss':
                side['losses'] += 1
            out['rows'].append((str(day), pid, bool(flag), t['Result'], t['Net'], r.get('mode')))
    return out
