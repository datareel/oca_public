# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The winter book (owner 12/08; oca_prod cpp/oca_winter/oca_winter.cpp's twin, the same files byte for byte): setups on
the coins with a Coinbase perpetual future, traded on a virtual perps account with perps fees, held past midnight:

    trend_short    the last closed hourly bar under its 24 and 72 hour averages and down trend_drop_pct over 24 hours:
                   short at the next price, out after trend_hold_h hours or at the stop trend_stop_pct over the entry
    flush_long     down flush_drop_pct over 4 hours: long at the next price, out after flush_hold_h hours or at the stop
                   flush_stop_pct under the entry (oi_flush_filter: the newest daily open interest change must be down)
    funding_short  funding_short on: funding funding_z standard deviations over its 72 hour mean (crowded longs)
    ai_short       (12/09) an AI policy core whose trading/trade_settings.json has ai_shorts true (the owner's switch):
                   the shorts of its AI's newest applied trade plan (agent/<day>/decisions.jsonl: entries with side
                   "short", sell, stop, target, dollars, hold_hours) open when a closed 5 minute bar after the plan
                   trades at the sell price, then work their stop and target; a newer plan naming an open short again
                   moves its stop and target; {"side": "short", "cover": true} covers it at the next price. The agent's
                   KILL file stops new ones; its policy cap max_position_dollars caps the size.

    python3 -m oca_winter cycle|status [--now UNIX]

Reads   $OCA_DATA/var/oca_market/candles/ONE_HOUR/<day>/<P>.jsonl and FIVE_MINUTE, var/oca_market/futures/<day>.jsonl,
        trading/winter_settings.json, trading/trade_settings.json (ai_shorts), agent/<day>/decisions.jsonl,
        agent/policy.json, agent/KILL
Writes  $OCA_DATA/trading/coinbase/virtual_winter/{account.json,<day>.jsonl}
Virtual only: it never sends an order.
"""
from __future__ import annotations

import argparse
import calendar
import datetime
import json
import math
import os
import re
import sys
import time
from dataclasses import dataclass, field
from zoneinfo import ZoneInfo

from oca_common import paths

ET = ZoneInfo('America/New_York')
NAN = math.nan


@dataclass
class Settings:
    enabled: bool = True
    start_cash: float = 25000.0
    trade_dollars: float = 2000.0
    fee_pct: float = 0.05
    slippage_pct: float = 0.05
    max_open: int = 6
    trend_short: bool = True
    flush_long: bool = True
    trend_drop_pct: float = 3.0
    trend_stop_pct: float = 5.0
    flush_drop_pct: float = 6.0
    flush_stop_pct: float = 10.0
    trend_hold_h: int = 24
    flush_hold_h: int = 12
    skip: set = field(default_factory=lambda: {'PAXG'})     # gold, not crypto
    oi_flush_filter: bool = False
    funding_short: bool = False
    funding_z: float = 2.0
    funding_hold_h: int = 24
    funding_stop_pct: float = 6.0


def load_settings(path) -> Settings:
    s = Settings()
    if not os.path.exists(path):
        return s
    j = json.load(open(path, encoding='utf-8'))
    for k in ('start_cash', 'trade_dollars', 'fee_pct', 'slippage_pct', 'trend_drop_pct', 'trend_stop_pct',
              'flush_drop_pct', 'flush_stop_pct', 'funding_z', 'funding_stop_pct'):
        if k in j:
            setattr(s, k, float(j[k]))
    for k in ('max_open', 'trend_hold_h', 'flush_hold_h', 'funding_hold_h'):
        if k in j:
            setattr(s, k, int(j[k]))
    for k in ('enabled', 'trend_short', 'flush_long', 'oi_flush_filter', 'funding_short'):
        if k in j:
            setattr(s, k, bool(j[k]))
    if 'skip' in j:
        s.skip = {str(x) for x in j['skip']}
    return s


def parse_utc(s) -> int:
    """YYYY-MM-DDTHH:MM:SSZ -> unix seconds (0 = unreadable)."""
    m = re.match(r'^\s*(\d+)-(\d+)-(\d+)T(\d+):(\d+):(\d+)', s if isinstance(s, str) else '')
    if not m:
        return 0
    return int(calendar.timegm(tuple(int(x) for x in m.groups())))


def oca_day(t: int) -> datetime.date:
    return datetime.datetime.fromtimestamp(t, ET).date()


def iso_et(t: int) -> str:
    return datetime.datetime.fromtimestamp(t, ET).strftime('%Y-%m-%dT%H:%M:%S')


def et_text_utc(t: str) -> int:
    m = re.match(r'^\s*(\d+)-(\d+)-(\d+)T(\d+):(\d+):(\d+)', t or '')
    if not m:
        return 0
    return int(datetime.datetime(*(int(x) for x in m.groups()), tzinfo=ET).timestamp())


def _no_constant(x):
    raise ValueError('not JSON: %s' % x)         # NaN / Infinity: nlohmann refuses the line, so do we


def loads(text):
    return json.loads(text, parse_constant=_no_constant)


def _llround(x: float) -> int:
    return int(math.floor(x + 0.5)) if x >= 0 else -int(math.floor(-x + 0.5))


def _lines(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as fh:
            return fh.read().splitlines()
    except OSError:
        return []


def load_bars(d, product: str, now: int, days: int) -> list:
    """The bars (t, o, h, l, c) of one coin from the day folders of the last `days` OCA days, by start time."""
    by = {}
    today = oca_day(now)
    for k in range(-days, 2):
        for line in _lines(os.path.join(d, (today + datetime.timedelta(days=k)).isoformat(), product + '.jsonl')):
            if not line:
                continue
            try:
                j = loads(line)
                b = (parse_utc(j['start']), float(j['open']), float(j['high']), float(j['low']), float(j['close']))
            except (ValueError, KeyError, TypeError):
                continue
            if b[0]:
                by[b[0]] = b
    return [by[t] for t in sorted(by)]


def perp_roots(d, now: int) -> list:
    """The perpetual roots (BTC, ETH ...) of the newest futures day file of the last 4 days."""
    roots = set()
    today = oca_day(now)
    for k in range(4):
        if roots:
            break
        for line in _lines(os.path.join(d, (today - datetime.timedelta(days=k)).isoformat() + '.jsonl')):
            try:
                j = loads(line)
            except ValueError:
                continue
            if isinstance(j, dict) and j.get('perpetual') is True and isinstance(j.get('root'), str) \
                    and not j.get('trading_disabled', False):
                if not j['root'].startswith('CDE'):
                    roots.add(j['root'])
    return sorted(roots)


def perp_series(d, now: int, days: int) -> dict:
    """The perpetuals' hourly open interest and funding (the newest snapshot of each hour), per root."""
    out = {}
    today = oca_day(now)
    for k in range(-days, 2):
        for line in _lines(os.path.join(d, (today + datetime.timedelta(days=k)).isoformat() + '.jsonl')):
            if '"perpetual": true' not in line and '"perpetual":true' not in line:
                continue
            try:
                j = loads(line)
            except ValueError:
                continue
            r = j.get('root', '') if isinstance(j, dict) else ''
            t = parse_utc(j.get('timestamp_utc', ''))
            if not r or not t or t > now:
                continue
            h = out.setdefault(r, {}).setdefault(t // 3600 * 3600, [NAN, NAN])
            oi, f = j.get('open_interest'), j.get('funding_rate')
            if isinstance(oi, (int, float)) and not isinstance(oi, bool):
                h[0] = float(oi)
            if isinstance(f, (int, float)) and not isinstance(f, bool):
                h[1] = float(f)
    return out


def perp_at(m: dict, t: int):
    """The value at hour t (or the newest hour before it, within 2 hours)."""
    keys = [k for k in m if k <= t]
    if not keys:
        return None
    k = max(keys)
    return m[k] if t - k <= 7200 else None


def perp_read(ps: dict, root: str, t: int) -> dict:
    r = {'have': False, 'oi4': NAN, 'oi24': NAN, 'funding': NAN, 'funding_z': NAN}
    m = ps.get(root)
    if m is None:
        return r
    now, h4, h24 = perp_at(m, t), perp_at(m, t - 4 * 3600), perp_at(m, t - 24 * 3600)
    if now is None:
        return r
    r['have'] = True
    if h4 is not None and h4[0] > 0 and now[0] == now[0]:
        r['oi4'] = now[0] / h4[0] - 1
    if h24 is not None and h24[0] > 0 and now[0] == now[0]:
        r['oi24'] = now[0] / h24[0] - 1
    r['funding'] = now[1]
    f = [m[k][1] for k in sorted(m) if t - 72 * 3600 < k <= t and m[k][1] == m[k][1]]
    if len(f) >= 24 and r['funding'] == r['funding']:
        mean = 0.0
        for x in f:
            mean += x
        mean /= len(f)
        v = 0.0
        for x in f:
            v += (x - mean) * (x - mean)
        sd = math.sqrt(v / (len(f) - 1))
        if sd > 0:
            r['funding_z'] = (r['funding'] - mean) / sd
    return r


def _dump1(o) -> str:
    return json.dumps(o, indent=1, ensure_ascii=False)


def _compact(o) -> str:
    return json.dumps(o, separators=(',', ':'), ensure_ascii=False)


class Book:
    def __init__(self, d: str):
        self.dir = d
        self.acct = {}

    def load(self, start_cash: float) -> None:
        os.makedirs(self.dir, exist_ok=True)
        f = os.path.join(self.dir, 'account.json')
        if os.path.exists(f):
            self.acct = json.load(open(f, encoding='utf-8'))
        else:
            self.acct = {'created': '', 'start_cash': float(start_cash), 'cash': float(start_cash), 'realized': 0.0,
                         'fees': 0.0, 'trades': 0, 'wins': 0, 'positions': {}, 'last_eval': {}}

    def save(self) -> None:
        f = os.path.join(self.dir, 'account.json')
        with open(f + '.tmp', 'w', encoding='utf-8') as o:
            o.write(_dump1(self.acct) + '\n')
        os.replace(f + '.tmp', f)

    def log(self, now: int, event: str, data: dict) -> None:
        r = {'time': iso_et(now), 'event': event}
        r.update(data)
        with open(os.path.join(self.dir, oca_day(now).isoformat() + '.jsonl'), 'a', encoding='utf-8') as o:
            o.write(_compact(r) + '\n')


def sma(b: list, i: int, n: int) -> float:
    """The mean close of the n bars before bar i."""
    s = 0.0
    for k in range(i - n, i):
        s += b[k][4]
    return s / n


@dataclass
class AiPlan:
    on: bool = False
    killed: bool = False
    plan_time: str = ''
    plan_t: int = 0
    max_position_dollars: float = 0.0
    shorts: list = field(default_factory=list)
    covers: set = field(default_factory=set)


def _pos_num(v) -> bool:
    return isinstance(v, (int, float)) and not isinstance(v, bool) and v > 0


def load_ai_plan(data: str, now: int) -> AiPlan:
    """The AI's shorts: the newest applied trade plan of the OCA day (agent/<day>/decisions.jsonl)."""
    a = AiPlan()
    try:
        j = loads(open(os.path.join(data, 'trading', 'trade_settings.json'), encoding='utf-8').read())
        a.on = isinstance(j, dict) and j.get('ai_shorts') is True
    except (OSError, ValueError):
        a.on = False
    if not a.on:
        return a
    a.killed = os.path.exists(os.path.join(data, 'agent', 'KILL'))
    try:
        j = loads(open(os.path.join(data, 'agent', 'policy.json'), encoding='utf-8').read())
        caps = j.get('caps') if isinstance(j, dict) else None
        v = caps.get('max_position_dollars') if isinstance(caps, dict) else None
        if isinstance(v, (int, float)) and not isinstance(v, bool):
            a.max_position_dollars = float(v)
    except (OSError, ValueError):
        pass
    last = None
    plans = []          # every applied plan of the day up to now, oldest first (12/21: an order's working time)
    for line in _lines(os.path.join(data, 'agent', oca_day(now).isoformat(), 'decisions.jsonl')):
        try:
            j = loads(line)
        except ValueError:
            continue
        if isinstance(j, dict) and j.get('point') == 'trade_plan' and j.get('status') == 'applied' and \
                et_text_utc(j.get('time', '') if isinstance(j.get('time'), str) else '') <= now:   # a replay: plans so far
            last = j
            plans.append(j)
    if last is None:
        return a
    a.plan_time = last.get('time', '') if isinstance(last.get('time'), str) else ''
    a.plan_t = et_text_utc(a.plan_time)
    for e in last.get('entries') if isinstance(last.get('entries'), list) else []:
        if not isinstance(e, dict) or e.get('side') != 'short' or not isinstance(e.get('product'), str):
            continue
        if e.get('cover') is True:
            a.covers.add(e['product'])
            continue
        if not (all(_pos_num(e.get(k)) for k in ('sell', 'stop', 'target')) and e['target'] < e['sell'] < e['stop']):
            continue
        # 12/21 fix: the order works from the first plan of the unbroken run of plans that name the same coin at the
        # same sell price (before, only a bar starting after the NEWEST plan counted, so with a plan every 5 minutes a
        # limit sell almost never filled); a new price starts a new order
        prod, sell, since = e['product'], float(e['sell']), a.plan_time
        for i in range(len(plans) - 2, -1, -1):
            xs = plans[i].get('entries')
            same = any(isinstance(x, dict) and x.get('side') == 'short' and x.get('product') == prod and
                       x.get('cover') is not True and isinstance(x.get('sell'), (int, float)) and
                       not isinstance(x.get('sell'), bool) and abs(x['sell'] - sell) <= 1e-9 * max(1.0, abs(sell))
                       for x in (xs if isinstance(xs, list) else []))
            if not same:
                break
            t = plans[i].get('time')
            since = t if isinstance(t, str) else since
        e = dict(e)
        e['since_t'] = et_text_utc(since)
        a.shorts.append(e)
    return a


def cycle(s: Settings, book: Book, candles: str, futures: str, now: int, ai: AiPlan) -> str:
    if ai.on and not isinstance(book.acct.get('ai_done'), dict):   # the plan time each AI short came from
        book.acct['ai_done'] = {}
    pos = book.acct['positions']
    last_eval = book.acct['last_eval']
    closed = opened = 0
    fee, slip = s.fee_pct / 100, s.slippage_pct / 100
    # exits first: the stop (and target) on the closed 5 minute bars since the entry, else the time limit at the last price
    for k in list(pos.keys()):
        p = dict(pos[k])
        product = p['product']
        ai_short = p.get('setup', '') == 'ai_short'
        # an AI short its newer plan names again: the plan's stop, target and hold from the plan's time on
        if ai_short and ai.on and ai.plan_t > p.get('check_from_utc', p['opened_utc']):
            for e in ai.shorts:
                if e['product'] != product:
                    continue
                # a newer plan naming the open short again is that short, not a new entry once this one closes
                book.acct['ai_done'][product] = ai.plan_time
                if e['stop'] != p['stop'] or e['target'] != p['target']:
                    p['stop'], p['target'], p['check_from_utc'], p['plan_time'] = e['stop'], e['target'], ai.plan_t, ai.plan_time
                    if 'hold_hours' in e:
                        p['until_utc'] = p['opened_utc'] + _llround(e['hold_hours'] * 3600)
                        p['until'] = iso_et(p['until_utc'])
                    pos[k] = p
                    book.log(now, 'moved', {'product': product, 'setup': 'ai_short', 'stop': p['stop'],
                                            'target': p['target'], 'plan_time': ai.plan_time})
        side = -1 if p['side'] == 'short' else 1
        entry, qty, stop = float(p['entry']), float(p['qty']), float(p['stop'])
        target = float(p['target']) if isinstance(p.get('target'), (int, float)) else 0.0
        opened_t, until = p['opened_utc'], p['until_utc']
        from_t = p.get('check_from_utc', opened_t)
        ex, how, last = NAN, '', NAN
        for (t, o, h, lo, c) in load_bars(os.path.join(candles, 'FIVE_MINUTE'), product, now, 2):
            if t + 300 > now or t < from_t:
                continue
            last = c
            if side < 0 and h >= stop:
                ex, how = max(stop, o) * (1 + slip), 'stop'
                break
            if side > 0 and lo <= stop:
                ex, how = min(stop, o) * (1 - slip), 'stop'
                break
            if target > 0 and side < 0 and lo <= target:     # a resting limit
                ex, how = min(target, o), 'target'
                break
            if target > 0 and side > 0 and h >= target:
                ex, how = max(target, o), 'target'
                break
        if ex != ex and ai_short and ai.on and product in ai.covers and ai.plan_t > from_t and last == last:
            ex, how = last * (1 - side * slip), 'cover'
        if ex != ex and until > 0 and now >= until and last == last:
            ex, how = last * (1 - side * slip), 'time'
        if ex != ex:
            continue
        gross = side * qty * (ex - entry)
        f = qty * ex * fee
        net = gross - f - p['entry_fee']
        book.acct['cash'] = book.acct['cash'] + p['margin'] + gross - f
        book.acct['realized'] = book.acct['realized'] + net
        book.acct['fees'] = book.acct['fees'] + f
        book.acct['trades'] = book.acct['trades'] + 1
        if net > 0:
            book.acct['wins'] = book.acct['wins'] + 1
        if p.get('setup', '') == 'ai_short':      # 12/21: a reopen needs a later bar
            book.acct.setdefault('ai_closed_at', {})[product] = now
        book.log(now, 'closed', {'product': product, 'setup': p['setup'], 'side': p['side'], 'how': how, 'entry': entry,
                                 'price': ex, 'qty': qty, 'gross': gross, 'fee': f, 'net': net,
                                 'opened': p.get('opened', '') if isinstance(p.get('opened'), str) else '',
                                 'reason': p.get('reason', '') if isinstance(p.get('reason'), str) else ''})   # the AI's learning DB
        del pos[k]
        closed += 1
    # entries: each coin's newest closed hourly bar, once
    ps = None
    for root in perp_roots(futures, now):
        if root in s.skip:
            continue
        product = root + '-USD'
        h = load_bars(os.path.join(candles, 'ONE_HOUR'), product, now, 5)
        while h and h[-1][0] + 3600 > now:
            h.pop()
        if len(h) < 74:
            continue
        i = len(h) - 1
        stamp = str(h[i][0])
        if last_eval.get(product) == stamp:
            continue
        last_eval[product] = stamp
        if now - (h[i][0] + 3600) > 3 * 3600:      # stale bars: no entry on old news
            continue
        if product in pos:
            continue
        c = h[i][4]
        r24, r4 = c / h[i - 24][4] - 1, c / h[i - 4][4] - 1
        setup, side, stop_pct, hold = '', 0, 0.0, 0
        pr = {'have': False, 'oi4': NAN, 'oi24': NAN, 'funding': NAN, 'funding_z': NAN}
        if s.oi_flush_filter or s.funding_short:
            if ps is None:
                ps = perp_series(futures, now, 4)
            pr = perp_read(ps, root, h[i][0] + 3600)
        oi_down24 = pr['oi24'] == pr['oi24'] and pr['oi24'] < 0
        if s.trend_short and c < sma(h, i, 24) and c < sma(h, i, 72) and r24 < -s.trend_drop_pct / 100:
            setup, side, stop_pct, hold = 'trend_short', -1, s.trend_stop_pct, s.trend_hold_h
        elif s.flush_long and r4 <= -s.flush_drop_pct / 100 and (not s.oi_flush_filter or oi_down24):
            setup, side, stop_pct, hold = 'flush_long', 1, s.flush_stop_pct, s.flush_hold_h
        elif s.funding_short and pr['funding_z'] == pr['funding_z'] and pr['funding_z'] >= s.funding_z:
            setup, side, stop_pct, hold = 'funding_short', -1, s.funding_stop_pct, s.funding_hold_h
        if not side:
            if s.flush_long and s.oi_flush_filter and r4 <= -s.flush_drop_pct / 100 and not oi_down24:
                book.log(now, 'refused', {'product': product, 'setup': 'flush_long',
                                          'why': 'open interest not down over 24h (shorts piling in, not a flush)',
                                          'oi24_pct': 100 * pr['oi24'] if pr['oi24'] == pr['oi24'] else None})
            continue
        own = sum(1 for v in pos.values() if v.get('setup', '') != 'ai_short')   # the AI's shorts: not this cap
        if own >= s.max_open:
            book.log(now, 'refused', {'product': product, 'setup': setup, 'why': '%d positions open' % s.max_open})
            continue
        # the next price: the newest closed 5 minute bar's close (the bar after the signal bar)
        px = NAN
        for b in load_bars(os.path.join(candles, 'FIVE_MINUTE'), product, now, 1):
            if b[0] + 300 <= now and b[0] >= h[i][0] + 3600:
                px = b[4]
        if px != px:
            del last_eval[product]                  # no fresh price yet: look again next cycle
            continue
        entry = px * (1 + side * slip)
        qty = s.trade_dollars / entry
        f = qty * entry * fee
        margin = s.trade_dollars
        if book.acct['cash'] < margin + f:
            book.log(now, 'refused', {'product': product, 'setup': setup, 'why': 'not enough cash'})
            continue
        stop = entry * (1 - side * stop_pct / 100)
        book.acct['cash'] = book.acct['cash'] - margin - f
        book.acct['fees'] = book.acct['fees'] + f
        pos[product] = {'product': product, 'setup': setup, 'side': 'short' if side < 0 else 'long', 'entry': entry,
                        'qty': qty, 'stop': stop, 'margin': margin, 'entry_fee': f, 'opened': iso_et(now),
                        'opened_utc': now, 'until_utc': now + hold * 3600, 'until': iso_et(now + hold * 3600),
                        'signal_bar': iso_et(h[i][0]), 'r24_pct': 100 * r24, 'r4_pct': 100 * r4}
        if pr['have']:
            pp = pos[product]
            if pr['oi4'] == pr['oi4']:
                pp['oi4_pct'] = 100 * pr['oi4']
            if pr['oi24'] == pr['oi24']:
                pp['oi24_pct'] = 100 * pr['oi24']
            if pr['funding'] == pr['funding']:
                pp['funding'] = pr['funding']
            if pr['funding_z'] == pr['funding_z']:
                pp['funding_z'] = pr['funding_z']
        book.log(now, 'opened', pos[product])
        opened += 1
    # the AI's shorts (12/09): a limit sell at the plan's price, filled by a closed 5 minute bar after the plan
    ai_opened = 0
    if ai.on and not ai.killed and ai.shorts:
        done = book.acct['ai_done']
        roots = set(perp_roots(futures, now))
        for e in ai.shorts:
            product = e['product']
            if product in pos:
                continue
            if done.get(product) == ai.plan_time:
                continue
            root = product[:-4] if len(product) > 4 and product.endswith('-USD') else ''
            if not root or root not in roots:
                done[product] = ai.plan_time
                book.log(now, 'refused', {'product': product, 'setup': 'ai_short', 'why': 'no Coinbase perpetual future',
                                          'plan_time': ai.plan_time})
                continue
            sell = float(e['sell'])
            px, fill_t = NAN, 0
            since_t = e.get('since_t', ai.plan_t)
            closed_at = book.acct.get('ai_closed_at')
            if isinstance(closed_at, dict) and isinstance(closed_at.get(product), int):   # never a bar before the last close
                since_t = max(since_t, closed_at[product])
            for (t, o, hi, lo, c) in load_bars(os.path.join(candles, 'FIVE_MINUTE'), product, now, 1):
                if t < since_t or t + 300 > now or hi < sell:
                    continue
                px = o * (1 - slip) if o >= sell else sell      # a gap over the sell price fills at the open
                fill_t = t + 300
                break
            if px != px:
                continue                            # not there yet: the order works while the plan stands
            if isinstance(e.get('dollars'), (int, float)):
                dollars = float(e['dollars'])
            else:
                dollars = ai.max_position_dollars if ai.max_position_dollars > 0 else s.trade_dollars
            if ai.max_position_dollars > 0:
                dollars = min(dollars, ai.max_position_dollars)
            qty = dollars / px
            f = qty * px * fee
            done[product] = ai.plan_time
            if book.acct['cash'] < dollars + f:
                book.log(now, 'refused', {'product': product, 'setup': 'ai_short', 'why': 'not enough cash',
                                          'plan_time': ai.plan_time})
                continue
            book.acct['cash'] = book.acct['cash'] - dollars - f
            book.acct['fees'] = book.acct['fees'] + f
            until = fill_t + _llround(e['hold_hours'] * 3600) if 'hold_hours' in e else 0
            pos[product] = {'product': product, 'setup': 'ai_short', 'side': 'short', 'entry': px, 'qty': qty,
                            'stop': e['stop'], 'target': e['target'], 'margin': dollars, 'entry_fee': f,
                            'opened': iso_et(fill_t), 'opened_utc': fill_t, 'until_utc': until,
                            'until': iso_et(until) if until else '', 'plan_time': ai.plan_time, 'sell': sell,
                            'reason': e.get('reason', '') if isinstance(e.get('reason'), str) else ''}
            book.log(now, 'opened', pos[product])
            opened += 1
            ai_opened += 1
    book.save()
    return 'winter: %d opened%s, %d closed, %d open; realized %.2f over %d trades (%d won)' % (
        opened, ' (%d AI shorts)' % ai_opened if ai_opened else '', closed, len(pos), book.acct['realized'],
        book.acct['trades'], book.acct['wins'])


def main(argv=None) -> int:
    p = argparse.ArgumentParser(prog='python3 -m oca_winter')
    p.add_argument('cmd', nargs='?', default='status')
    p.add_argument('--now', type=int, default=None)
    a = p.parse_args(argv)
    now = a.now if a.now is not None else int(time.time())
    data = paths.data_root()
    var = os.environ.get('OCAvar') or os.path.join(str(data), 'var')
    candles = os.path.join(var, 'oca_market', 'candles')
    futures = os.path.join(var, 'oca_market', 'futures')
    s = load_settings(os.path.join(str(data), 'trading', 'winter_settings.json'))
    book = Book(os.path.join(str(data), 'trading', 'coinbase', 'virtual_winter'))
    book.load(s.start_cash)
    if not book.acct.get('created'):
        book.acct['created'] = iso_et(now)
    if a.cmd == 'status':
        print(_dump1(book.acct))
        return 0
    if a.cmd != 'cycle':
        print('usage: oca_winter cycle|status [--now UNIX]', file=sys.stderr)
        return 2
    if not s.enabled:
        print('winter: off (winter_settings.json enabled false)')
        return 0
    print(cycle(s, book, candles, futures, now, load_ai_plan(str(data), now)))
    return 0
