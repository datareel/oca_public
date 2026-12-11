# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The virtual futures broker: a simulated Coinbase US futures account for the short side (DEV only; no API is called).
The same realistic fill rules as the spot virtual broker (virtual.py: closed bars after placing only, trade-through
or a seeded touch draw, volume participation in contracts, fast-market and outage rules, half spread + slippage on
marketable fills), plus what futures add:

  margin       a short posts contracts x size x price x the overnight short margin rate (futures.margin); orders that
               need more than the free collateral are refused (INSUFFICIENT_MARGIN)
  liquidation  a bar whose high reaches the position's liquidation estimate closes it there (+ slippage, taker fee),
               status LIQUIDATED: the stop must never let this happen (futures.stop_ok checks every plan)
  funding      perpetuals accrue hourly funding on each full hour held (futures.funding: shorts earn when positive)
  fees         futures_fee_pct of the notional per side

Orders: SELL_STOP (open a short when the price trades down to the trigger: a breakdown entry), BUY_BRACKET (the exit:
stop above, target below; a bar touching both counts as the stop), BUY_MARKET (flatten). Account file:
trading/coinbase/virtual_futures/account.json.
"""

from __future__ import annotations

import datetime
import json
import os
import tempfile
from pathlib import Path

import pandas as pd

from . import futures as FX
from .virtual import BrokerError, draw, naive_utc, utc_of

OPEN = ('OPEN',)


class VirtualFuturesBroker:
    def __init__(self, path, settings, clock, facts=None, bar_minutes=5):
        self.path, self.settings, self.clock = Path(path), settings, clock
        self.facts = {f['product_id']: f for f in (facts or [])}
        self.bar = datetime.timedelta(minutes=bar_minutes)
        if self.path.exists():
            self.state = json.loads(self.path.read_text())
        else:
            self.state = {'created': clock().isoformat(timespec='seconds'), 'start_cash': settings.virtual_futures_cash,
                          'cash': settings.virtual_futures_cash, 'positions': {}, 'orders': {}, 'last': {}, 'seq': 0,
                          'events': []}
            self.save()

    def save(self):
        self.path.parent.mkdir(parents=True, exist_ok=True)
        fd, tmp = tempfile.mkstemp(dir=self.path.parent, prefix='.account.', suffix='.tmp')
        with os.fdopen(fd, 'w') as f:
            json.dump(self.state, f, indent=1, default=str)
        os.replace(tmp, self.path)

    # ---- account ----

    def margin_used(self):
        return sum(p['margin'] for p in self.state['positions'].values())

    def free(self):
        held = 0.0
        for o in self.state['orders'].values():
            if o['status'] in OPEN and o['kind'] == 'SELL_STOP':
                f = self.facts.get(o['product'], {})
                held += FX.margin(o['contracts'] - o['filled'], o['trigger'], f)
        return round(self.state['cash'] - self.margin_used() - held, 2)

    def positions(self):
        return {k: v for k, v in self.state['positions'].items() if v['contracts']}

    def _fee(self, n, price, f):
        return FX.notional(n, price, f) * self.settings.futures_fee_pct / 100

    # ---- orders ----

    def _reject(self, cid, why, code):
        raise BrokerError('%s: %s' % (cid, why), status=400, code=code, error_class='reject')

    def place(self, o):
        cid = o['client_order_id']
        if cid in self.state['orders']:
            return self.state['orders'][cid]
        f = self.facts.get(o['product'])
        if not f:
            self._reject(cid, 'unknown futures product %s' % o['product'], 'UNKNOWN_PRODUCT')
        if f.get('trading_disabled') or f.get('cancel_only') or not f.get('session_open', True):
            self._reject(cid, 'product not tradable now', 'PRODUCT_TRADING_DISABLED')
        n = int(o['contracts'])
        if n < (f.get('base_min_size') or 1):
            self._reject(cid, 'under the minimum size', 'BELOW_MIN_SIZE')
        inc = f.get('price_increment')
        for k in ('trigger', 'stop', 'target'):
            v = o.get(k)
            if v and inc and inc == inc and abs(v / inc - round(v / inc)) > 1e-6:
                self._reject(cid, '%s %g not on the %g tick' % (k, v, inc), 'INVALID_PRICE_PRECISION')
        if o['kind'] == 'SELL_STOP':
            need = FX.margin(n, o['trigger'], f) + self._fee(n, o['trigger'], f)
            if need > self.free() + 0.01:
                self._reject(cid, 'margin %.2f over the free %.2f' % (need, self.free()), 'INSUFFICIENT_MARGIN')
            if not FX.stop_ok(o['trigger'], o['stop'], f):
                self._reject(cid, 'stop %g too close to the liquidation %g' % (
                    o['stop'], FX.liquidation(o['trigger'], f)), 'STOP_BEYOND_LIQUIDATION')
        self.state['seq'] += 1
        rec = {**o, 'contracts': n, 'filled': 0, 'avg': None, 'fee': 0.0, 'status': 'OPEN',
               'order_id': 'vfut-%d' % self.state['seq'], 'placed_utc': utc_of(self.clock()).isoformat()}
        self.state['orders'][cid] = rec
        if o['kind'] == 'BUY_MARKET':
            last = (self.state['last'].get(o['product']) or {}).get('price')
            if last is None:
                self._reject(cid, 'no price', 'NO_PRICE')
            self._fill_buy(rec, n, last * (1 + self._half(o['product']) + self.settings.slippage_pct / 100), f)
        self.save()
        return rec

    def cancel(self, cid):
        o = self.state['orders'].get(cid)
        if o and o['status'] in OPEN:
            o['status'] = 'CANCELLED'
            self.save()

    def order(self, cid):
        return self.state['orders'].get(cid)

    def _half(self, product):
        return self.settings.virtual_spread_pct / 2 / 100

    # ---- fills ----

    def _open_short(self, o, n, price, f):
        when = o.get('checked_utc') or o['placed_utc']
        pos = self.state['positions'].setdefault(o['product'], {'contracts': 0, 'entry': 0.0, 'margin': 0.0,
                                                                'funded_utc': when, 'opened_utc': when})
        total = -pos['contracts'] + n
        pos['entry'] = (pos['entry'] * -pos['contracts'] + price * n) / total
        pos['contracts'] = -total
        pos['margin'] = FX.margin(total, pos['entry'], f)
        pos['liquidation'] = FX.liquidation(pos['entry'], f)
        fee = self._fee(n, price, f)
        self.state['cash'] -= fee
        o['filled'] += n
        o['avg'] = price if o['avg'] is None else (o['avg'] * (o['filled'] - n) + price * n) / o['filled']
        o['fee'] += fee
        if o['filled'] >= o['contracts']:
            o['status'] = 'FILLED'

    def _fill_buy(self, o, n, price, f, status='FILLED'):
        pos = self.state['positions'].get(o['product'])
        if not pos or not pos['contracts']:
            o['status'] = 'CANCELLED'
            return
        n = min(n, -pos['contracts'])
        pnl = (pos['entry'] - price) * n * (f.get('contract_size') or 0)
        fee = self._fee(n, price, f)
        self.state['cash'] += pnl - fee
        pos['contracts'] += n
        pos['margin'] = FX.margin(-pos['contracts'], pos['entry'], f)
        o['filled'] += n
        o['avg'] = price if o['avg'] is None else (o['avg'] * (o['filled'] - n) + price * n) / o['filled']
        o['fee'] += fee
        o['pnl'] = o.get('pnl', 0.0) + pnl
        if o['filled'] >= o['contracts'] or not pos['contracts']:
            o['status'] = status
        if not pos['contracts']:
            del self.state['positions'][o['product']]

    def update(self, bars: dict):
        s = self.settings
        now = utc_of(self.clock())
        for product, df in bars.items():
            if df is None or not len(df):
                continue
            f = self.facts.get(product, {})
            self.state['last'][product] = {'price': float(df['Close'].iloc[-1])}
            df = df.copy()
            df.index = naive_utc(df.index)
            df = df[~df.index.duplicated(keep='last')].sort_index()
            atr = (df['High'] - df['Low']).shift(1).rolling(12, min_periods=3).mean()
            closed = df[df.index + self.bar <= now]
            self._fund(product, f, now)
            for t, b in closed.iterrows():
                pos = self.state['positions'].get(product)
                if pos and pos['contracts'] and b['High'] >= pos.get('liquidation', float('inf')) \
                        and t.isoformat() > pos['opened_utc']:
                    liq = {'client_order_id': 'liq-%s-%s' % (product, t.isoformat()), 'product': product,
                           'kind': 'LIQUIDATION', 'contracts': -pos['contracts'], 'filled': 0, 'avg': None,
                           'fee': 0.0, 'status': 'OPEN', 'placed_utc': t.isoformat()}
                    self.state['orders'][liq['client_order_id']] = liq
                    self._fill_buy(liq, liq['contracts'], pos['liquidation'] * (1 + s.slippage_pct / 100), f,
                                   status='LIQUIDATED')
                    for o in self.state['orders'].values():
                        if o['product'] == product and o['status'] in OPEN and o['kind'] == 'BUY_BRACKET':
                            o['status'] = 'CANCELLED'
                    continue
                fast = atr.get(t) == atr.get(t) and atr.get(t) and (b['High'] - b['Low']) > s.virtual_fast_range_atr * atr.get(t)
                vol = float(b['Volume']) if 'Volume' in b and b['Volume'] == b['Volume'] else None
                cap = vol * s.virtual_participation_pct / 100 if vol is not None else float('inf')
                for o in sorted([o for o in self.state['orders'].values() if o['product'] == product
                                 and o['status'] in OPEN], key=lambda o: o['kind'] != 'BUY_BRACKET'):
                    if t < datetime.datetime.fromisoformat(o['placed_utc']) or (
                            o.get('checked_utc') and t.isoformat() <= o['checked_utc']):
                        continue
                    o['checked_utc'] = t.isoformat()
                    left = o['contracts'] - o['filled']
                    n = int(min(left, cap)) if cap != float('inf') else left
                    if n <= 0:
                        continue
                    slip = self._half(product) + s.slippage_pct / 100
                    if o['kind'] == 'SELL_STOP' and b['Low'] <= o['trigger']:
                        px = min(o['trigger'], float(b['Open'])) * (1 - slip)
                        if fast:
                            px = min(px, float(b['Close']))
                        self._open_short(o, n, px, f)
                    elif o['kind'] == 'BUY_BRACKET':
                        if b['High'] >= o['stop']:
                            px = max(o['stop'], float(b['Open'])) * (1 + slip)
                            if fast:
                                px = max(px, float(b['High']))
                            self._fill_buy(o, n, px, f)
                            o['exit'] = 'stop'
                        elif b['Low'] <= o['target'] * (1 - s.virtual_through_pct / 100) or (
                                b['Low'] <= o['target'] and draw(o['client_order_id'], t) < s.virtual_touch_fill_prob):
                            self._fill_buy(o, n, o['target'], f)
                            o['exit'] = 'target'
        self.save()

    def _fund(self, product, f, now):
        pos = self.state['positions'].get(product)
        if not pos or not pos['contracts'] or not f.get('perpetual'):
            return
        since = datetime.datetime.fromisoformat(pos['funded_utc'])
        hours = int((now - since).total_seconds() // 3600)
        if hours <= 0:
            return
        last = (self.state['last'].get(product) or {}).get('price') or pos['entry']
        paid = FX.funding(-pos['contracts'], last, f, hours)
        self.state['cash'] -= paid
        pos['funding'] = pos.get('funding', 0.0) + paid
        pos['funded_utc'] = (since + datetime.timedelta(hours=hours)).isoformat()
