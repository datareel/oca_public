# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
One trader day as lanes, one per coin (oca_prod cpp/ocamon/flow_model.h carried over): the orders placed, filled
and cancelled, the refusals and mode changes from trading/coinbase/<mode>/<day>.jsonl, the 5 minute prices of the
coin (var/oca_market/candles/FIVE_MINUTE/<day>/<coin>.jsonl, the main root's), the position now (account.json,
today only) and the closed trades of the day (screeners/cip/trader/cip_trader_trades.csv). Read only.
"""

from __future__ import annotations

import datetime
import os

from . import cockpit_model as ck
from .common import NAN, dump, et_of, fnum, isnan, jstr, num, parse_line, read_csv, read_json


def sec_of(t: str) -> int:
    if len(t) < 19:
        return -1
    try:
        return int(t[11:13]) * 3600 + int(t[14:16]) * 60 + int(t[17:19])
    except ValueError:
        return -1


class Mark:
    def __init__(self, sec, kind, price=NAN, q=0.0, text=''):
        self.sec, self.kind, self.price, self.qty, self.text = sec, kind, price, q, text


class Lane:
    def __init__(self, product=''):
        self.product, self.state, self.entry_mode, self.exit_mode = product, '', '', ''
        self.marks, self.prices = [], []
        self.levels = None
        self.held = self.bought = self.sold = self.buy_cost = self.sell_value = 0.0
        self.net = NAN
        self.placed = self.fills = self.cancels = self.refusals = self.open_orders = 0
        self.last_refusal = ''

    def avg_buy(self):
        return self.buy_cost / self.bought if self.bought > 0 else NAN


class Day:
    def __init__(self):
        self.root = self.main_root = self.mode = self.day = self.path = ''
        self.exists = False
        self.lanes, self.events = [], []
        self.goal = None
        self.cycles, self.last_cycle_sec = 0, -1


def modes(root):
    try:
        return sorted(n for n in os.listdir(root + '/trading/coinbase') if os.path.isdir(root + '/trading/coinbase/' + n))
    except OSError:
        return []


def days(root, mode):
    try:
        names = os.listdir(root + '/trading/coinbase/' + mode)
    except OSError:
        return []
    return sorted((n[:10] for n in names if len(n) == 16 and n[10:] == '.jsonl'), reverse=True)


def _cut(text, n):
    b = text.encode('utf-8')
    return text if len(b) <= n else b[:n].decode('utf-8', 'replace')


def load(main_root, root, mode, day, today, upto=-1):
    d = Day()
    d.root, d.main_root, d.mode, d.day = root, main_root, mode, day
    d.path = root + '/trading/coinbase/' + mode + '/' + day + '.jsonl'
    lanes, intents, last_status = {}, {}, {}

    def lane(p):
        if p not in lanes:
            lanes[p] = Lane()
        lanes[p].product = p
        return lanes[p]
    try:
        with open(d.path, encoding='utf-8', errors='replace') as f:
            lines = f.read().split('\n')
        d.exists = True
    except OSError:
        lines = []
    for line in lines:
        try:
            e = parse_line(line)
        except ValueError:
            continue
        if not isinstance(e, dict):
            continue
        ev, t = jstr(e, 'event'), jstr(e, 'time')
        sec = sec_of(t)
        if upto >= 0 and sec > upto:
            break
        if ev == 'cycle_ok':
            d.cycles += 1
            d.last_cycle_sec = sec
            continue
        if ev == 'goal':
            d.goal = e
            continue
        prod = jstr(e, 'product')
        if ev in ('placed', 'previewed'):
            it = e['intent'] if 'intent' in e else e
            prod = jstr(it, 'product')
            intents[jstr(it, 'client_order_id')] = it
            ln = lane(prod)
            ln.placed += 1
            ln.marks.append(Mark(sec, 'sell_placed' if jstr(it, 'side') == 'SELL' else 'buy_placed',
                                 num(it, 'limit_price', num(it, 'stop_price', NAN)), num(it, 'base_size'),
                                 jstr(it, 'side') + ' ' + jstr(it, 'order_type') + ' ' + jstr(it, 'leg') + ' ' +
                                 jstr(it, 'purpose') + (' (preview)' if ev == 'previewed' else '')))
        elif ev == 'status':
            oid, st = jstr(e, 'client_order_id'), jstr(e, 'status')
            if last_status.get(oid, '') == st:
                continue
            last_status[oid] = st
            ln = lane(prod)
            it = intents.get(oid, {})
            sell = jstr(it, 'side') == 'SELL'
            if st == 'FILLED' or num(e, 'filled_qty') > 0:
                q, p = num(e, 'filled_qty'), num(e, 'filled_price', NAN)
                ln.marks.append(Mark(sec, 'sell_fill' if sell else 'buy_fill', p, q,
                                     ('SOLD ' if sell else 'BOUGHT ') + jstr(e, 'filled_qty') + ' @ ' +
                                     jstr(e, 'filled_price') + ' (' + jstr(it, 'leg') + ')'))
                ln.fills += 1
                if not isnan(p):
                    if sell:
                        ln.sold += q
                        ln.sell_value += q * p
                    else:
                        ln.bought += q
                        ln.buy_cost += q * p
            elif st in ('CANCELLED', 'EXPIRED', 'FAILED'):
                ln.marks.append(Mark(sec, 'cancel', num(it, 'limit_price', NAN), 0.0,
                                     st + ' ' + jstr(it, 'side') + ' ' + jstr(it, 'leg')))
                ln.cancels += 1
        elif ev == 'refused':
            ln = lane(prod)
            ln.refusals += 1
            ln.last_refusal = jstr(e, 'reason')
            ln.marks.append(Mark(sec, 'refused', text=ln.last_refusal))
        elif ev in ('entry_mode', 'exit_mode'):
            ln = lane(prod)
            mt = jstr(e, 'mode') or jstr(e, ev)
            if ev == 'entry_mode':
                ln.entry_mode = mt
            else:
                ln.exit_mode = mt
            if isinstance(e.get('levels'), dict):
                ln.levels = e['levels']
            ln.marks.append(Mark(sec, 'mode', text=ev + ' ' + mt))
        elif ev == 'gate_flag':
            ln = lane(prod)
            ln.marks.append(Mark(sec, 'gate', num(e, 'price', NAN), text=jstr(e, 'reason')))
        elif ev == 'flattened':
            for k in sorted(lanes):
                lanes[k].marks.append(Mark(sec, 'flatten', text='flattened'))
        elif 'error' in ev or ev == 'rejected':
            if prod:
                lane(prod).marks.append(Mark(sec, 'error', text=_cut(dump(e), 200)))
        if ev != 'status' or num(e, 'filled_qty') > 0 or jstr(e, 'status') != 'OPEN':
            rest = {k: v for k, v in e.items() if k not in ('time', 'event', 'product')}
            text = dump(rest)
            if len(text.encode('utf-8')) > 300:
                text = _cut(text, 300) + '...'
            d.events.append(ck.Event(t[11:19] if len(t) >= 19 else t, ev, prod, text))
    if day == today and upto < 0:
        acct = read_json(root + '/trading/coinbase/' + mode + '/account.json')
        if isinstance(acct, dict):
            pos = acct.get('positions')
            if isinstance(pos, dict):
                for k in sorted(pos):
                    v = pos[k]
                    q = float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else 0.0
                    if q > 0:
                        lane(k).held = q
            orders = acct.get('orders')
            if isinstance(orders, dict):
                for k in sorted(orders):
                    if jstr(orders[k], 'status') in ('OPEN', 'PENDING', 'QUEUED'):
                        lane(jstr(orders[k], 'product')).open_orders += 1
    sm = read_json(root + '/screeners/cip/trader/cip_trader.json')
    if isinstance(sm, dict) and jstr(sm, 'mode') == mode:
        for r in read_csv(root + '/screeners/cip/trader/cip_trader_trades.csv'):
            p = r.get('Product', '')
            if r.get('Day', '') == day and p in lanes:
                ln = lanes[p]
                ln.net = (0.0 if isnan(ln.net) else ln.net) + fnum(r.get('Net', ''))
    for k in sorted(lanes):
        ln = lanes[k]
        if not ln.product:
            continue
        ln.state = (('Exiting' if ln.sold > 0 else 'Held') if ln.held > 0 else 'Working' if ln.open_orders else
                    'Closed' if ln.fills else 'Cancelled' if ln.placed else 'Refused')
        _prices(main_root, day, upto, ln)
        d.lanes.append(ln)
    rank = {'Held': 0, 'Exiting': 1, 'Working': 2, 'Closed': 3, 'Cancelled': 4}
    d.lanes.sort(key=lambda ln: (rank.get(ln.state, 5), ln.product))
    return d


def _prices(main_root, day, upto, ln):
    try:
        with open(main_root + '/var/oca_market/candles/FIVE_MINUTE/' + day + '/' + ln.product + '.jsonl',
                  encoding='utf-8', errors='replace') as f:
            lines = f.read().split('\n')
    except OSError:
        return
    for pl in lines:
        try:
            c = parse_line(pl)
        except ValueError:
            continue
        st = jstr(c, 'start')
        close = c.get('close') if isinstance(c, dict) else None
        if len(st) < 19 or not isinstance(close, (int, float)) or isinstance(close, bool):
            continue
        try:
            utc = datetime.datetime(int(st[0:4]), int(st[5:7]), int(st[8:10]), int(st[11:13]), int(st[14:16]),
                                    tzinfo=datetime.timezone.utc)
        except ValueError:
            continue
        et = et_of(int(utc.timestamp()) + 300)
        if et.strftime('%Y-%m-%d') != day:
            continue
        sec = et.hour * 3600 + et.minute * 60
        if upto >= 0 and sec > upto:
            break
        ln.prices.append((sec, float(close)))
