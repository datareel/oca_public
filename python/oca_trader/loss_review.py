# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The daily loss review: every losing trade of a day documented (OSA's osa_sip/loss_review.py carried over to crypto;
the owner 11/02 for OSA: "every loss documented with all exact entry/exit points, times, technicals, news headlines with
times, and candle patterns"). Both books: the long trader (trading/coinbase/<mode>/<day>.jsonl) and the futures
shorts (trading/coinbase/virtual_futures/<day>.jsonl).

For each losing round trip, one record:
  the book, the coin, the entry style and exit plan; each entry and exit fill (price, ET time, client order id, leg);
  the planned levels (entry_mode levels, stop, targets); $ and % P&L and fees; technicals at the entry and the exit
  on 5 minute bars (day VWAP from 00:00 ET, EMA9 / EMA20 / SMA50, MACD line / signal / histogram and its 3 bar slope,
  RSI14, Parabolic SAR, relative volume, % from the day's high / low and from the day's open); the candle shapes at
  the entry and the exit (hammer, shooting star, engulfing, doji, big body); the hourly setups (oca_patterns) of the
  6 hours before the entry; what BTC did from the entry to the exit (crypto moves with BTC); the market regime
  (oca_market/regime.py) and the weekend flag; the coin's news headlines (oca_news) from 24 hours before the entry
  through the exit (ET time, source, headline, tone and weight); what the coin did after the exit (max up / down over 30 and
  60 minutes and to 23:55 ET); and the rule-based likely causes (causes()).

Writes $OCAtrading/coinbase/<book>/losses/<day>.jsonl (one line a loss version; the last line of an id is the current
one) and <day>.md (the readable review: the summary first, then one section a loss). INTERNAL ONLY: trades and
news headlines never go to the website (the uploads take screeners/ trees only). Patterns, not predictions: the
causes describe what happened, never what will.

A loss already written is skipped once final (its after-exit window ended); one still inside it is looked at again.

    python3 -m oca_trader.loss_review [--day YYYY-MM-DD] [--mode virtual] [--force]
"""

from __future__ import annotations

import argparse
import datetime
import json
import math
import os
import sys
from pathlib import Path

import pandas as pd

from oca_common import clock

GRAN = 'FIVE_MINUTE'
BAR_MIN = 5
DAY_END = datetime.time(23, 55)
MAX_NEWS = 30
SHORTS_BOOK = 'virtual_futures'


# ---- paths and records ----

def losses_dir(trading: Path, book: str) -> Path:
    return Path(trading) / 'coinbase' / book / 'losses'


def load_records(path: Path) -> dict:
    """{id: the latest record} of a day's jsonl (a later line of an id is its newer version)."""
    out = {}
    try:
        with open(path, encoding='utf-8') as fh:
            for line in fh:
                try:
                    r = json.loads(line)
                except ValueError:
                    continue
                if isinstance(r, dict) and r.get('id'):
                    out[r['id']] = r
    except OSError:
        pass
    return out


def _et(text) -> pd.Timestamp | None:
    """A ledger time (naive ET, or aware) as an aware ET timestamp."""
    if not text:
        return None
    t = pd.Timestamp(text)
    if t.tzinfo is not None:
        return t.tz_convert(clock.MARKET_TZ)
    # a naive ledger time in the fall-back hour (01:00-02:00 twice) is read as the first one (EDT), and a time in the
    # spring-forward gap moves forward: a ledger line never stops the review
    return t.tz_localize(clock.MARKET_TZ, ambiguous=True, nonexistent='shift_forward')


def _r(x, n=6):
    if x is None:
        return None
    try:
        x = float(x)
    except (TypeError, ValueError):
        return None
    return None if math.isnan(x) else round(x, n)


# ---- indicators (pandas frames: Open High Low Close Volume, an ET index of bar starts) ----

def _ema(s, n):
    return s.ewm(span=n, adjust=False).mean()


def _rsi(c, n=14):
    if len(c) <= n:
        return None
    d = c.diff()
    up = d.clip(lower=0).ewm(alpha=1 / n, adjust=False).mean()
    dn = (-d.clip(upper=0)).ewm(alpha=1 / n, adjust=False).mean()
    if not dn.iloc[-1]:
        return 100.0
    return round(100 - 100 / (1 + up.iloc[-1] / dn.iloc[-1]), 1)


def _psar(b, af0=0.02, step=0.02, amax=0.2):
    """(sar, 'up' | 'down') of the last bar (Wilder's Parabolic SAR)."""
    if len(b) < 3:
        return None, None
    hi, lo = b['High'].values, b['Low'].values
    up, af, ep, sar = True, af0, hi[0], lo[0]
    for i in range(1, len(b)):
        sar = sar + af * (ep - sar)
        if up:
            sar = min(sar, lo[i - 1], lo[i - 2] if i > 1 else lo[i - 1])
            if lo[i] < sar:
                up, sar, ep, af = False, ep, lo[i], af0
            elif hi[i] > ep:
                ep, af = hi[i], min(amax, af + step)
        else:
            sar = max(sar, hi[i - 1], hi[i - 2] if i > 1 else hi[i - 1])
            if hi[i] > sar:
                up, sar, ep, af = True, ep, hi[i], af0
            elif lo[i] < ep:
                ep, af = lo[i], min(amax, af + step)
    return _r(sar), ('up' if up else 'down')


def frame(rows) -> pd.DataFrame:
    """CANDLE rows -> Open High Low Close Volume on an ET index (bar starts), oldest first."""
    if not rows:
        return pd.DataFrame(columns=['Open', 'High', 'Low', 'Close', 'Volume'])
    df = pd.DataFrame(rows)
    idx = pd.to_datetime(df['start'], utc=True).dt.tz_convert(clock.MARKET_TZ)
    out = pd.DataFrame({'Open': df['open'].astype(float).values, 'High': df['high'].astype(float).values,
                        'Low': df['low'].astype(float).values, 'Close': df['close'].astype(float).values,
                        'Volume': df['volume'].astype(float).values}, index=idx.values)
    out.index = pd.DatetimeIndex(out.index).tz_convert(clock.MARKET_TZ) if out.index.tz else \
        pd.DatetimeIndex(out.index).tz_localize('UTC').tz_convert(clock.MARKET_TZ)
    return out[~out.index.duplicated(keep='last')].sort_index()


def _closed(df, at):
    return df[df.index + pd.Timedelta(minutes=BAR_MIN) <= at]


def technicals(df: pd.DataFrame, at: pd.Timestamp, price: float, day: str) -> dict:
    """The technicals at `at` (aware ET): only bars closed by then count."""
    if df is None or df.empty or at is None:
        return {}
    closed = _closed(df, at)
    if closed.empty:
        return {}
    today = closed[closed.index.strftime('%Y-%m-%d') == day]
    out = {'price': _r(price)}
    if len(today):
        tp = (today['High'] + today['Low'] + today['Close']) / 3
        vol = today['Volume']
        out['vwap'] = _r((tp * vol).sum() / vol.sum()) if vol.sum() > 0 else None
        hod, lod, op = float(today['High'].max()), float(today['Low'].min()), float(today['Open'].iloc[0])
        out['pct_from_hod'] = _r((price / hod - 1) * 100, 2) if hod else None
        out['pct_from_lod'] = _r((price / lod - 1) * 100, 2) if lod else None
        out['pct_from_day_open'] = _r((price / op - 1) * 100, 2) if op else None
    c = closed['Close']
    if len(c) >= 9:
        out['ema9_5m'] = _r(_ema(c, 9).iloc[-1])
    if len(c) >= 20:
        out['ema20_5m'] = _r(_ema(c, 20).iloc[-1])
    if len(c) >= 50:
        out['sma50_5m'] = _r(c.iloc[-50:].mean())
    if len(c) >= 30:
        macd = _ema(c, 12) - _ema(c, 26)
        sig = _ema(macd, 9)
        hist = macd - sig
        out.update({'macd_5m': _r(macd.iloc[-1], 8), 'macd_signal_5m': _r(sig.iloc[-1], 8),
                    'macd_hist_5m': _r(hist.iloc[-1], 8),
                    'macd_hist_slope3_5m': _r((hist.iloc[-1] - hist.iloc[-4]) / 3, 9) if len(hist) >= 4 else None})
    out['rsi14_5m'] = _rsi(c)
    out['psar_5m'], out['psar_trend_5m'] = _psar(closed.iloc[-120:])
    if len(closed) >= 21:
        v = closed['Volume']
        avg = v.iloc[-21:-1].mean()
        out['rel_volume_5m'] = _r(v.iloc[-1] / avg, 2) if avg else None
    return out


def candles_at(df: pd.DataFrame, at: pd.Timestamp) -> list:
    """The shapes of the last two closed 5 minute bars at `at`: plain words, direction long / short / none."""
    if df is None or df.empty or at is None:
        return []
    b = _closed(df, at).iloc[-2:]
    if len(b) < 1:
        return []
    out = []
    o, h, l, c = (float(b[k].iloc[-1]) for k in ('Open', 'High', 'Low', 'Close'))
    rng = h - l
    if rng <= 0:
        return [{'name': 'flat bar', 'direction': 'none'}]
    body = abs(c - o)
    upper, lower = h - max(o, c), min(o, c) - l
    if body <= 0.1 * rng:
        out.append({'name': 'doji', 'direction': 'none'})
    if lower >= 2 * body and upper <= body and body > 0:
        out.append({'name': 'hammer', 'direction': 'long'})
    if upper >= 2 * body and lower <= body and body > 0:
        out.append({'name': 'shooting star', 'direction': 'short'})
    if body >= 0.7 * rng:
        out.append({'name': 'big %s body' % ('green' if c > o else 'red'), 'direction': 'long' if c > o else 'short'})
    if len(b) == 2:
        po, pc = float(b['Open'].iloc[0]), float(b['Close'].iloc[0])
        covers = max(o, c) >= max(po, pc) and min(o, c) <= min(po, pc)      # the body covers the prior body
        if pc < po and c > o and covers:                                     # (crypto bars rarely gap)
            out.append({'name': 'bullish engulfing', 'direction': 'long'})
        if pc > po and c < o and covers:
            out.append({'name': 'bearish engulfing', 'direction': 'short'})
    return out


def setups_before(hourly: pd.DataFrame, at: pd.Timestamp, hours=6) -> list:
    """The oca_patterns hourly setups found in the `hours` before the entry (setup name, time, note)."""
    if hourly is None or hourly.empty or at is None:
        return []
    from oca_patterns import setups
    done = hourly[hourly.index + pd.Timedelta(hours=1) <= at]
    out = []
    for d in setups.detect(done):
        t = pd.Timestamp(d['time']).tz_convert(clock.MARKET_TZ)
        if at - pd.Timedelta(hours=hours) <= t <= at:
            out.append({'setup': d['setup'], 'time': t.strftime('%H:%M'), 'note': d.get('note', '')})
    return out


def after_exit(df: pd.DataFrame, at: pd.Timestamp, price: float, day: str, now: pd.Timestamp,
               short: bool = False) -> dict:
    """Max up / down % after the exit over 30 and 60 minutes and to 23:55 ET (complete once that has passed).
    For a short, 'back_against' is how far it ran back up (the stop's side)."""
    if df is None or df.empty or not price or at is None:
        return {'complete': False}
    end_day = pd.Timestamp('%s %s' % (day, DAY_END.strftime('%H:%M')), tz=clock.MARKET_TZ)
    out = {}
    for name, end in (('30m', at + pd.Timedelta(minutes=30)), ('60m', at + pd.Timedelta(minutes=60)),
                      ('day_end', end_day)):
        w = df[(df.index >= at.floor('5min') + pd.Timedelta(minutes=BAR_MIN)) & (df.index < end)]
        out['max_up_%s_pct' % name] = _r((float(w['High'].max()) / price - 1) * 100, 2) if len(w) else None
        out['max_down_%s_pct' % name] = _r((float(w['Low'].min()) / price - 1) * 100, 2) if len(w) else None
    out['complete'] = bool(now >= max(end_day, at + pd.Timedelta(minutes=60)))
    return out


def price_at(df: pd.DataFrame, at: pd.Timestamp):
    """The close of the last bar closed by `at` (None without bars)."""
    if df is None or df.empty or at is None:
        return None
    c = _closed(df, at)
    return float(c['Close'].iloc[-1]) if len(c) else None


# ---- the trades ----

def long_trips(records: list, day: str) -> list:
    """The losing round trips of a long ledger: per coin, its BUY and SELL fills (from the status updates), the
    plan, the exit plan and the result (oca_trader.report.day_trades decides win or loss)."""
    from oca_trader.ledger import Ledger
    from oca_trader.report import day_trades
    import tempfile
    with tempfile.NamedTemporaryFile('w', suffix='.jsonl', delete=False) as f:
        for r in records:
            f.write(json.dumps(r, default=str) + '\n')
        tmp = f.name
    try:
        trades, _ = day_trades(datetime.date.fromisoformat(day), Ledger(Path(tmp)), None)
    finally:
        os.unlink(tmp)
    intents, last = {}, {}
    fills = {}
    events = {}
    levels, modes, stops, decided = {}, {}, {}, {}
    for r in records:
        ev = r.get('event')
        pid = r.get('product') or (r.get('intent') or {}).get('product')
        if ev == 'placed':
            intents[r['intent']['client_order_id']] = r['intent']
        elif ev == 'status':
            cid = r.get('client_order_id')
            q = float(r.get('filled_qty') or 0)
            if q > last.get(cid, 0.0) and r.get('filled_price'):
                it = intents.get(cid, {})
                fills.setdefault(pid, []).append({
                    'side': it.get('side'), 'leg': it.get('leg'), 'purpose': it.get('purpose'),
                    'price': _r(r['filled_price'], 8), 'qty': _r(q - last.get(cid, 0.0), 8),
                    'time': str(r.get('time')), 'client_order_id': cid, 'limit': it.get('limit_price'),
                    'stop': it.get('stop_price')})
                last[cid] = q
        elif ev == 'entry_mode' and pid:
            modes.setdefault(pid, r.get('mode'))
            decided.setdefault(pid, str(r.get('time')))
            if r.get('levels'):
                levels[pid] = r['levels']
        elif ev == 'stop_moved' and pid:
            stops[pid] = r.get('stop_price')
        if pid and ev in ('rejected', 'error', 'cancel_requested', 'replaced', 'stop_moved', 'kill', 'flattened',
                          'gate_flag'):
            events.setdefault(pid, []).append({'event': ev, 'time': str(r.get('time')),
                                               'detail': str(r.get('reason') or r.get('why') or r.get('error') or
                                                             r.get('stop_price') or '')[:200]})
    out = []
    for t in trades:
        if t.get('Result') != 'Loss':
            continue
        pid = t['Product']
        fs = fills.get(pid, [])
        out.append({'book': 'long', 'product': pid, 'side': 'long', 'entry_style': t.get('Entry') or modes.get(pid),
                    'decision_time': decided.get(pid),
                    'exit_plan': t.get('Exit_Mode'), 'exits_text': t.get('Exits'),
                    'entries': [f for f in fs if f['side'] == 'BUY'],
                    'exits': [f for f in fs if f['side'] == 'SELL'],
                    'plan': levels.get(pid) or {}, 'last_stop': stops.get(pid),
                    'net': t.get('Net'), 'net_pct': _r(t.get('Net_Pct'), 6), 'fees': t.get('Fees'),
                    'cost': t.get('Cost'), 'avg_entry': _r(t.get('Avg_Buy'), 8), 'avg_exit': _r(t.get('Avg_Sell'), 8),
                    'events': events.get(pid, [])})
    return out


def short_trips(records: list, day: str) -> list:
    """The losing shorts (oca_trader/shorts.py ledger): entry_filled .. closed with pnl < 0. The price is the
    futures contract's; `spot` is the coin the plan read."""
    plans, opened, out = {}, {}, []
    for r in records:
        ev = r.get('event')
        if ev == 'entry_placed':
            plans[r.get('product')] = r
        elif ev == 'entry_filled':
            opened[r.get('product')] = r
        elif ev == 'closed' and (r.get('pnl') or 0) < 0:
            pid = r.get('product')
            e = opened.pop(pid, {})
            p = plans.get(pid, {})
            ep, xp = e.get('price'), r.get('price')
            out.append({'book': SHORTS_BOOK, 'product': p.get('spot') or pid, 'contract': pid, 'side': 'short',
                        'entry_style': 'short below the trigger', 'exit_plan': 'bracket', 'exits_text': r.get('how'),
                        'decision_time': str(p.get('time')) if p.get('time') else None,
                        'entries': [{'side': 'SELL', 'leg': 'se', 'price': ep, 'qty': e.get('contracts'),
                                     'time': str(e.get('time')), 'client_order_id': e.get('client_order_id')}],
                        'exits': [{'side': 'BUY', 'leg': r.get('how'), 'price': xp, 'qty': e.get('contracts'),
                                   'time': str(r.get('time')), 'client_order_id': ''}],
                        'plan': {k: p.get(k) for k in ('trigger', 'stop', 'target') if k in p},
                        'last_stop': p.get('stop'), 'net': r.get('pnl'),
                        'net_pct': _r((ep / xp - 1) if ep and xp else None, 6),
                        'fees': _r((r.get('fee') or 0) + (e.get('fee') or 0), 6), 'cost': None,
                        'avg_entry': ep, 'avg_exit': xp, 'events': [], 'spot_entry': None})
    return out


def news_for(product: str, since: pd.Timestamp, until: pd.Timestamp, env=None) -> list:
    """The coin's headlines from since to until: the enriched oca_news store items whose `products` hold it."""
    from oca_news import store
    out = []
    day = since.date()
    while day <= until.date():
        for it in store.read_day(day, env):
            t = _et(it.get('time'))
            if t is None or not (since <= t <= until):
                continue
            if product in (it.get('products') or []):
                out.append({'time': t.strftime('%m-%d %H:%M'), 'source': it.get('source'),
                            'title': (it.get('title') or '')[:200], 'tone': it.get('tone'),
                            'weight': it.get('weight')})
        day += datetime.timedelta(days=1)
    out.sort(key=lambda n: n['time'])
    return out[-MAX_NEWS:]


def regime_on(day: str, env=None) -> dict:
    """The market regime of the day (the last regime_history line of that day, else regime.json when it is today)."""
    from oca_market import regime as R
    path = os.path.join(R.folder(env, read=True), 'regime_history.jsonl')
    best = None
    try:
        for line in open(path, encoding='utf-8'):
            try:
                r = json.loads(line)
            except ValueError:
                continue
            if str(r.get('last_date', '')) <= day:
                best = r
    except OSError:
        pass
    if best is None:
        cur = R.read(env)
        if cur and cur.get('last_date') == day:
            best = cur
    return {k: (best or {}).get(k) for k in ('state', 'drawdown_pct', 'fear_greed', 'btc_funding_rate')}


def causes(rec: dict) -> list:
    """Rule-based likely causes, plain words. The first rules are the ones a fix can act on."""
    out = []
    short = rec.get('side') == 'short'
    ev = {e['event'] for e in rec.get('events') or []}
    if 'gate_flag' in ev:
        out.append('flagged by the downtrend gate (record only)')
    if ev & {'rejected', 'error'}:
        out.append('order trouble (a reject or an error on this coin)')
    te = rec.get('tech_entry') or {}
    price = te.get('price') or rec.get('avg_entry')
    vwap, sma, slope = te.get('vwap'), te.get('sma50_5m'), te.get('macd_hist_slope3_5m')
    if price and not short and ((sma and price > sma * 1.08) or
                                (vwap and price > vwap * 1.03 and slope is not None and slope < 0)):
        out.append('chased extended (far over VWAP / SMA50 with momentum fading)')
    if price and short and vwap and price < vwap * 0.97:
        out.append('shorted extended (far under VWAP)')
    # the trend when the trader DECIDED to enter (entry_mode / entry_placed), not at the fill: a limit buy fills on a
    # dip, so at the fill it is nearly always under VWAP (11/19 backtest: at the decision, flagged trades made money)
    td = rec.get('tech_decision') or {}
    dp, dv, de = td.get('price'), td.get('vwap'), td.get('ema20_5m')
    if dp and dv and de and td.get('psar_trend_5m'):
        if not short and dp < dv and dp < de and td['psar_trend_5m'] == 'down':
            out.append('decided in a downtrend (under VWAP and EMA20, SAR down when the entry was planned)')
        if short and dp > dv and dp > de and td['psar_trend_5m'] == 'up':
            out.append('decided in an uptrend (over VWAP and EMA20, SAR up when the short was planned)')
    shapes = rec.get('candles_entry') or []
    against = 'long' if short else 'short'
    if sum(1 for p in shapes if p['direction'] == against) > sum(1 for p in shapes if p['direction'] != against
                                                                and p['direction'] != 'none'):
        out.append('%s candle at the entry' % ('bullish' if short else 'bearish'))
    btc = rec.get('btc_move_pct')
    if btc is not None and ((not short and btc <= -1.0) or (short and btc >= 1.0)):
        out.append('BTC moved %+.1f%% during the trade (the market pulled it)' % btc)
    if rec.get('news') and rec.get('price_entry_30m') and price and \
            ((not short and rec['price_entry_30m'] < price) or (short and rec['price_entry_30m'] > price)):
        out.append('news fade (headlines before the entry, then the move reversed)')
    plan = rec.get('plan') or {}
    stop = rec.get('last_stop') or plan.get('stop') or plan.get('Stop_Exit')
    xs = [float(x['price']) for x in rec.get('exits') or [] if x.get('price')]
    if stop and xs and ((not short and min(xs) < stop * 0.99) or (short and max(xs) > stop * 1.01)):
        out.append('slipped through the stop')
    after = rec.get('after') or {}
    entry = rec.get('avg_entry')
    if stop and entry and abs(entry - stop) / entry < 0.015 and rec.get('avg_exit'):
        back = after.get('max_down_60m_pct' if short else 'max_up_60m_pct')
        if back is not None and ((not short and rec['avg_exit'] * (1 + back / 100) > entry) or
                                 (short and rec['avg_exit'] * (1 + back / 100) < entry)):
            out.append('stop too tight (back past the entry within 60 min)')
    if rec.get('weekend'):
        out.append('weekend (thin books; weekends lost in the 30 day study)')
    if (rec.get('regime') or {}).get('state') in ('bear', 'winter') and not short:
        out.append('crypto winter regime' if rec['regime']['state'] == 'winter' else 'bear market regime')
    text = str(rec.get('exits_text') or '')
    if 'flatten' in text:
        t1 = plan.get('Sell_Target_1') or plan.get('target')
        out.append('flatten at the end of the day%s' % (' (never reached Target 1)' if t1 else ''))
    return out or ['stop hit (no rule matched)']


# ---- one day ----

def _ledgers(trading: Path, day: str, mode: str) -> list:
    out = []
    for book in (mode, SHORTS_BOOK):
        p = Path(trading) / 'coinbase' / book / ('%s.jsonl' % day)
        if p.exists():
            recs = []
            for line in p.read_text().splitlines():
                try:
                    recs.append(json.loads(line))
                except ValueError:
                    continue
            out.append((book, recs))
    return out


def _bars_loader(env=None):
    from oca_apis.providers import registry
    from oca_market.bars import BarStore
    store = BarStore(registry.MarketData(), env)

    def load(product, gran, start, end):
        return store.candles(product, gran, start.to_pydatetime(), end.to_pydatetime())
    return load


def review(day: str, mode: str = 'virtual', env=None, bars=None, now=None, force=False, trading=None) -> list:
    """Review every loss of the day (both books), write the jsonl + md, return the current records."""
    from oca_common import paths
    trading = Path(trading or paths.folder('trading', env))
    bars = bars or _bars_loader(env)
    now = pd.Timestamp(now or datetime.datetime.now(datetime.timezone.utc)).tz_convert(clock.MARKET_TZ)
    d0 = pd.Timestamp(day, tz=clock.MARKET_TZ)
    weekend = clock.is_weekend(datetime.date.fromisoformat(day))
    regime = regime_on(day, env)
    written = []
    cache = {}

    def frames(product, gran):
        k = (product, gran)
        if k not in cache:
            back = pd.Timedelta(days=3 if gran == 'ONE_HOUR' else 1)
            try:
                cache[k] = frame(bars(product, gran, d0 - back, min(d0 + pd.Timedelta(days=1), now)))
            except Exception:                    # noqa: BLE001 - a coin without bars still gets its fills
                cache[k] = frame([])
        return cache[k]

    for book, recs in _ledgers(trading, day, mode):
        out_dir = losses_dir(trading, book)
        jpath = out_dir / ('%s.jsonl' % day)
        have = load_records(jpath)
        trips = short_trips(recs, day) if book == SHORTS_BOOK else long_trips(recs, day)
        seq, current = {}, []
        for t in trips:
            seq[t['product']] = seq.get(t['product'], 0) + 1
            rid = 'loss:%s:%s:%s:%d' % (day, book, t['product'], seq[t['product']])
            old = have.get(rid)
            if old and old.get('final') and not force:
                current.append(old)
                continue
            t_in = _et(t['entries'][0]['time']) if t['entries'] else None
            t_out = _et(t['exits'][-1]['time']) if t['exits'] else None
            df = frames(t['product'], GRAN)
            btc = frames('BTC-USD', GRAN)
            hourly = frames(t['product'], 'ONE_HOUR')
            p_in = t['entries'][0]['price'] if t['entries'] else None
            p_out = t['exits'][-1]['price'] if t['exits'] else None
            if t['side'] == 'short':                     # the coin's own price for the technicals
                p_in, p_out = price_at(df, t_in) or p_in, price_at(df, t_out) or p_out
            rec = dict(t, id=rid, day=day, mode=book, weekend=weekend, regime=regime,
                       entry_time=t_in.strftime('%H:%M:%S') if t_in is not None else None,
                       exit_time=t_out.strftime('%H:%M:%S') if t_out is not None else None,
                       held_min=_r((t_out - t_in).total_seconds() / 60, 1) if t_in is not None and t_out is not None
                       else None)
            rec['tech_entry'] = technicals(df, t_in, p_in, day) if p_in else {}
            t_dec = _et(t.get('decision_time'))
            p_dec = price_at(df, t_dec)
            rec['tech_decision'] = technicals(df, t_dec, p_dec, day) if p_dec else {}
            rec['tech_exit'] = technicals(df, t_out, p_out, day) if p_out else {}
            rec['candles_entry'] = candles_at(df, t_in)
            rec['candles_exit'] = candles_at(df, t_out)
            rec['setups_before'] = setups_before(hourly, t_in)
            b_in, b_out = price_at(btc, t_in), price_at(btc, t_out)
            rec['btc_move_pct'] = _r((b_out / b_in - 1) * 100, 2) if b_in and b_out else None
            p30 = price_at(df, t_in + pd.Timedelta(minutes=30)) if t_in is not None else None
            rec['price_entry_30m'] = _r(p30, 8)
            rec['news'] = news_for(t['product'], t_in - pd.Timedelta(hours=24), t_out, env) \
                if t_in is not None and t_out is not None else []
            rec['after'] = after_exit(df, t_out, p_out, day, now, t['side'] == 'short')
            rec['causes'] = causes(rec)
            rec['final'] = bool(rec['after'].get('complete'))
            rec['reviewed_at'] = clock.stamp(now.to_pydatetime())
            rec['narrative'] = narrative(rec)
            out_dir.mkdir(parents=True, exist_ok=True)
            with open(jpath, 'a', encoding='utf-8') as fh:
                fh.write(json.dumps(rec, default=str, sort_keys=True) + '\n')
            current.append(rec)
        if current:
            write_md(out_dir / ('%s.md' % day), day, book, current)
        written += current
    return written


def narrative(rec: dict) -> str:
    return '%s %s (%s): %s at %s %s, out at %s %s, net %s; likely: %s.' % (
        rec['product'], rec['side'], rec['mode'], rec.get('entry_style') or 'entered',
        rec.get('avg_entry'), rec.get('entry_time') or '?', rec.get('avg_exit'), rec.get('exit_time') or '?',
        rec.get('net'), '; '.join(rec.get('causes') or []))


def summary(recs: list) -> dict:
    by = {}
    for r in recs:
        for c in r.get('causes') or []:
            k = c.split(' (')[0]
            by[k] = by.get(k, 0) + 1
    return {'losses': len(recs), 'net': _r(sum(r.get('net') or 0 for r in recs), 2),
            'causes': sorted(by.items(), key=lambda kv: (-kv[1], kv[0]))}


def _fmt_tech(t: dict) -> str:
    keys = ('price', 'vwap', 'ema9_5m', 'ema20_5m', 'sma50_5m', 'rsi14_5m', 'macd_hist_5m', 'macd_hist_slope3_5m',
            'psar_trend_5m', 'rel_volume_5m', 'pct_from_hod', 'pct_from_lod', 'pct_from_day_open')
    return ', '.join('%s %s' % (k, t[k]) for k in keys if t.get(k) is not None) or 'no bars'


def write_md(path: Path, day: str, book: str, recs: list) -> None:
    s = summary(recs)
    lines = ['# Loss review %s (%s)' % (day, book), '',
             'INTERNAL ONLY. Data analysis, not financial advice. Patterns, not predictions.', '',
             '%d losses, net %s. Likely causes: %s.' % (s['losses'], s['net'],
                                                       ', '.join('%s %d' % kv for kv in s['causes']) or 'none'), '']
    for r in recs:
        lines += ['## %s %s, net %s (%s)' % (r['product'], r['side'], r.get('net'), r.get('net_pct')), '',
                  r.get('narrative', ''), '',
                  '- Entry style %s, exit plan %s, exits %s; held %s min%s%s' % (
                      r.get('entry_style'), r.get('exit_plan'), r.get('exits_text'), r.get('held_min'),
                      '; weekend' if r.get('weekend') else '',
                      '; regime %s' % r['regime']['state'] if (r.get('regime') or {}).get('state') else ''),
                  '- Plan: %s; last stop %s' % (json.dumps(r.get('plan'), sort_keys=True, default=str),
                                               r.get('last_stop'))]
        for f in r.get('entries', []) + r.get('exits', []):
            lines.append('- %s %s %s at %s (%s, %s)' % (f.get('time'), f.get('side'), f.get('qty'), f.get('price'),
                                                       f.get('leg'), f.get('client_order_id')))
        lines += ['- Technicals when the entry was planned (%s): %s' % (
                      (r.get('decision_time') or '?')[11:19], _fmt_tech(r.get('tech_decision') or {})),
                  '- Technicals at entry: %s' % _fmt_tech(r.get('tech_entry') or {}),
                  '- Technicals at exit: %s' % _fmt_tech(r.get('tech_exit') or {}),
                  '- Candles at entry: %s; at exit: %s' % (
                      ', '.join(p['name'] for p in r.get('candles_entry') or []) or 'none',
                      ', '.join(p['name'] for p in r.get('candles_exit') or []) or 'none'),
                  '- Hourly setups in the 6 h before: %s' % (
                      ', '.join('%s %s' % (x['setup'], x['time']) for x in r.get('setups_before') or []) or 'none'),
                  '- BTC during the trade: %s%%' % r.get('btc_move_pct'),
                  '- After the exit: %s' % ', '.join('%s %s' % (k, v) for k, v in sorted((r.get('after') or {}).items())),
                  '- Events: %s' % ('; '.join('%s %s %s' % (e['time'], e['event'], e['detail'])
                                              for e in r.get('events') or []) or 'none')]
        news = r.get('news') or []
        lines.append('- News (%d):' % len(news) if news else '- News: none')
        for n in news:
            lines.append('  - %s %s: %s (%s %s)' % (n['time'], n.get('source'), n['title'], n.get('tone'),
                                                     n.get('weight')))
        lines.append('')
    tmp = path.with_suffix('.md.tmp')
    tmp.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    os.replace(tmp, path)


def main(argv=None) -> int:
    p = argparse.ArgumentParser(prog='python3 -m oca_trader.loss_review')
    p.add_argument('--day', default=None, help='YYYY-MM-DD (default: today, the ET day)')
    p.add_argument('--mode', default='virtual')
    p.add_argument('--force', action='store_true', help='review final losses again')
    args = p.parse_args(argv)
    day = args.day or str(clock.oca_day())
    recs = review(day, args.mode, force=args.force)
    s = summary(recs)
    print('%s: %d losses, net %s; %s' % (day, s['losses'], s['net'],
                                         ', '.join('%s %d' % kv for kv in s['causes']) or 'no losses'))
    return 0


if __name__ == '__main__':
    sys.exit(main())
