# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The virtual broker: the only broker DEV trades (owner 11/18: "in DEV will only use the virtual trader"). A local
simulated Coinbase account, modeled on open_crypto's PaperBroker and on OSA's virtual broker (osa_sip
broker/virtual.py: "realistic: high-volume orders may not get placed or filled, very fast price swings typically
don't fill; account for every condition where a fill is not realistic"). No broker API is ever called.

The account lives in trading/coinbase/virtual/account.json (under the core's root) and carries over from day to
day: cash, positions {product: qty}, orders by client_order_id, the last price of each product.

THE FILL MODEL. Every knob is a virtual_* trade setting. Deterministic: the one random draw (a limit the bar only
touched) is seeded by the order id and the bar time, so a replay gives the same fills. Fills come only from
CLOSED bars that started at or after the order was placed (the bar the order went in on never fills it; a missing
bar is no fill, never interpolated), walked in time order. In each bar:

  outage        a product in cancel-only, trading-disabled or not-online status (the Coinbase product facts) fills
                nothing; a gap of virtual_gap_minutes or more between bars is an outage: nothing fills in it, and on
                the bar it reopens limits do not fill and stops fill at the reopen price
  low volume    a bar under virtual_min_bar_volume_usd fills nothing
  wide spread   the recorded Coinbase book spread (else the bar's range on a thin bar, else virtual_spread_pct) over
                virtual_max_spread_pct: limits do not fill
  fast market   a bar whose range is over virtual_fast_range_atr x the ATR of the 12 bars before it (flash moves,
                liquidation cascades), or that gaps through a buy limit (the bar before closed above it, this one
                opens under it): limit buys do not fill; stops fill at the bar's low
  limit queue   a limit fills when price trades THROUGH it by virtual_through_pct; a bar that only touches it fills
                with virtual_touch_fill_prob
  volume        an order fills at most virtual_participation_pct of the bar's volume (shared by the product's orders
                in that bar); the rest keeps working (status OPEN with filled_qty, at the average price)
  weekend       Saturday and Sunday ET: participation and touch chance x virtual_weekend_liquidity_factor
  marketable    market and stop fills pay half the spread plus slippage_pct, and the taker fee; resting limits pay
                the maker fee

AT PLACEMENT, the refusals Coinbase itself would give (BrokerError with the Coinbase code, error_class 'reject'):
the product rules shared with the Coinbase broker (oca_apis.brokers.rules: trading disabled, cancel only, limit
only, post only, under the minimum size, size or price off the increments, a limit more than
virtual_max_through_pct through the last price), insufficient funds, a sell over the free position, an order over
virtual_max_order_pct_adv of the 24 h volume. And API failures, virtual_api_fail_pct of the order calls
(deterministic by order id): a rate limit (not placed), or a timeout after sending (placed, state unknown until the
next order() call), so the trader's error streak and reconcile paths are exercised.
"""

from __future__ import annotations

import datetime
import hashlib
import json
import os
import tempfile
from pathlib import Path

import pandas as pd

from oca_apis.brokers import base as api_base
from oca_apis.brokers import rules as product_rules

from . import planner
from .ledger import DUST, OPEN_STATUSES
from .strategy import px

KEEP_DAYS = 7          # finished orders older than this are dropped from the account file
MARKET_TZ = 'America/New_York'
ATR_BARS = 12
THIN_BAR_FACTOR = 10   # a bar under 10x the minimum dollar volume is thin: its range is the spread proxy


class BrokerError(Exception):
    """An order or account request failed. error_class: reject / rate / infra / auth (oca_apis.brokers.base)."""

    def __init__(self, message: str, status=None, code=None, auth_failure: bool = False, error_class: str = 'infra',
                 unknown: bool = False):
        super().__init__(message)
        self.status, self.code, self.auth_failure = status, code, auth_failure
        self.error_class, self.unknown = error_class, unknown


def naive_et(index) -> pd.DatetimeIndex:
    idx = pd.DatetimeIndex(index)
    return idx.tz_convert(MARKET_TZ).tz_localize(None) if idx.tz is not None else idx


def naive_utc(index) -> pd.DatetimeIndex:
    """Bar times in UTC (naive): they never repeat, unlike US Eastern times when the clocks go back."""
    idx = pd.DatetimeIndex(index)
    if idx.tz is None:
        idx = idx.tz_localize(MARKET_TZ, ambiguous=True, nonexistent='shift_forward')
    return idx.tz_convert('UTC').tz_localize(None)


def utc_of(local: datetime.datetime) -> datetime.datetime:
    """A naive US Eastern time (the trader's clock, which keeps datetime's fold) as naive UTC."""
    from zoneinfo import ZoneInfo
    aware = local.replace(tzinfo=ZoneInfo(MARKET_TZ))
    return aware.astimezone(datetime.timezone.utc).replace(tzinfo=None)


def draw(*parts) -> float:
    """A repeatable number in [0, 1) from the parts (order id, bar time)."""
    h = hashlib.sha256('|'.join(str(p) for p in parts).encode()).digest()
    return int.from_bytes(h[:8], 'big') / 2 ** 64


def _weekend_utc(t: datetime.datetime) -> bool:
    et = t.replace(tzinfo=datetime.timezone.utc).astimezone(__import__('zoneinfo').ZoneInfo(MARKET_TZ))
    return et.weekday() >= 5


def _snap(value: float, step: float, direction: str) -> float:
    """value on a multiple of step, rounded down or up (a tiny tolerance keeps exact multiples)."""
    import math
    q = value / step
    n = math.floor(q + 1e-9) if direction == 'down' else math.ceil(q - 1e-9)
    decimals = max(0, -int(math.floor(math.log10(step)))) if step < 1 else 0
    return round(n * step, decimals + 2)


class VirtualBroker:
    """A simulated Coinbase account with the realistic fill model."""
    fills = True

    def __init__(self, path: Path, settings, clock, bar_minutes: int = 5):
        self.path = Path(path)
        self.settings = settings
        self.clock = clock
        self.bar = datetime.timedelta(minutes=bar_minutes)
        self.products = {}      # product_id -> PRODUCT facts (status flags, increments, 24 h volume)
        self.books = {}         # product_id -> the last BOOK row
        if self.path.exists():
            try:
                self.state = json.loads(self.path.read_text())
            except ValueError as error:
                raise BrokerError(f"cannot read the virtual account {self.path}: {error}") from error
        else:
            self.state = {'created': clock().isoformat(timespec='seconds'), 'start_cash': settings.virtual_cash,
                          'cash': settings.virtual_cash, 'positions': {}, 'orders': {}, 'last': {}, 'seq': 0}
            self.save()

    # ---- account ----

    def account_id(self) -> str:
        return f"virtual account ({self.path})"

    def save(self) -> None:
        now = self.clock()
        orders = self.state['orders']
        for cid in [c for c, o in orders.items() if o['status'] not in OPEN_STATUSES
                    and now - datetime.datetime.fromisoformat(o['placed_at']) > datetime.timedelta(days=KEEP_DAYS)]:
            del orders[cid]
        self.path.parent.mkdir(parents=True, exist_ok=True)
        fd, tmp = tempfile.mkstemp(dir=self.path.parent, prefix='.account.', suffix='.tmp')
        try:
            with os.fdopen(fd, 'w') as f:
                json.dump(self.state, f, indent=1, default=str)
            os.replace(tmp, self.path)
        except BaseException:
            Path(tmp).unlink(missing_ok=True)
            raise

    def _open(self, product: str | None = None, side: str | None = None) -> list[dict]:
        return [o for o in self.state['orders'].values() if o['status'] in OPEN_STATUSES
                and (product is None or o['product'] == product) and (side is None or o['side'] == side)]

    def cash(self) -> float:
        """Cash not held by working buys."""
        fee = self.settings.maker_fee_pct / 100
        held = sum((o['base_size'] - o['filled_qty']) * o['limit_price'] * (1 + fee) for o in self._open(side='BUY'))
        return round(self.state['cash'] - held, 2)

    def total_cash(self) -> float:
        return round(self.state['cash'], 2)

    def positions(self) -> dict:
        return {p: q for p, q in self.state['positions'].items() if q > DUST}

    def last_price(self, product: str):
        return (self.state['last'].get(product) or {}).get('price')

    # ---- market facts ----

    def set_products(self, rows) -> None:
        """PRODUCT rows (oca_apis.records): status flags, increments, 24 h volume, for the placement rules."""
        for r in rows or []:
            if r.get('product_id'):
                self.products[r['product_id']] = r

    def set_book(self, book: dict) -> None:
        if book and book.get('product_id'):
            self.books[book['product_id']] = book

    def _tradable(self, product: str) -> bool:
        p = self.products.get(product)
        if not p:
            return True
        return not (p.get('trading_disabled') or p.get('cancel_only')
                    or (p.get('status') not in (None, '', 'online')))

    def _spread_pct(self, product: str, bar) -> float:
        b = self.books.get(product) or {}
        sp = b.get('spread_pct')
        if sp is not None and sp == sp:
            return float(sp)
        volume = bar['Volume'] if 'Volume' in bar else None
        if volume is None or volume != volume:
            return self.settings.virtual_spread_pct
        usd = float(bar['Close']) * float(volume)
        if usd < self.settings.virtual_min_bar_volume_usd * THIN_BAR_FACTOR and bar['Close']:
            return (float(bar['High']) - float(bar['Low'])) / float(bar['Close']) * 100
        return self.settings.virtual_spread_pct

    # ---- market data and fills ----

    def update(self, bars: dict) -> None:
        """New bars per product: the last prices, then the fills of the open orders."""
        now = utc_of(self.clock())
        for product, df in bars.items():
            if df is None or len(df) == 0:
                continue
            self.state['last'][product] = {'price': float(df['Close'].iloc[-1]), 'time': str(naive_et(df.index)[-1])}
            df = df.copy()
            df.index = naive_utc(df.index)
            df = df[~df.index.duplicated(keep='last')].sort_index()
            rng = (df['High'] - df['Low'])
            atr = rng.shift(1).rolling(ATR_BARS, min_periods=3).mean()
            prev_t = pd.Series(df.index, index=df.index).shift(1)
            prev_close = df['Close'].shift(1)
            closed = df[df.index + self.bar <= now]
            used = {}
            orders = sorted(self._open(product), key=lambda o: (o['side'] != 'SELL', o['placed_utc']))
            for o in orders:   # exits (stops) first, then buys
                start = max(self._placed_utc(o), datetime.datetime.fromisoformat(o['checked_utc'])
                            if o.get('checked_utc') else datetime.datetime.min)
                for t, bar in closed[closed.index >= start].iterrows():
                    o['checked_utc'] = (t + datetime.timedelta(seconds=1)).isoformat()
                    ctx = {'atr': atr.get(t), 'prev_t': prev_t.get(t), 'prev_close': prev_close.get(t), 't': t}
                    if self._bar_fill(o, bar, ctx, used):
                        break
        self.save()

    @staticmethod
    def _placed_utc(o: dict) -> datetime.datetime:
        return datetime.datetime.fromisoformat(o['placed_utc'])

    def _bar_fill(self, o: dict, bar, ctx: dict, used: dict) -> bool:
        """Fill what this bar allows. True when the order is done (filled), so later bars are not walked."""
        s = self.settings
        t = ctx['t']
        if not self._tradable(o['product']):
            o['why_not'] = 'product not tradable (status)'
            return False
        volume = float(bar['Volume']) if 'Volume' in bar and bar['Volume'] == bar['Volume'] else None
        if volume is not None and float(bar['Close']) * volume < s.virtual_min_bar_volume_usd:
            o['why_not'] = 'bar volume under the minimum'
            return False
        reopen = (ctx['prev_t'] is not None and not pd.isna(ctx['prev_t'])
                  and (t - ctx['prev_t']) >= datetime.timedelta(minutes=s.virtual_gap_minutes))
        weekend = _weekend_utc(t)
        liq = s.virtual_weekend_liquidity_factor if weekend else 1.0
        spread = self._spread_pct(o['product'], bar)
        rng = float(bar['High']) - float(bar['Low'])
        atr = ctx['atr']
        fast = atr is not None and atr == atr and atr > 0 and rng > s.virtual_fast_range_atr * atr
        through = s.virtual_through_pct / 100
        key = (o['product'], str(t))
        # volume unknown (a source without it): no participation cap, as OSA does for bars without volume
        capacity = (max(0.0, volume * s.virtual_participation_pct / 100 * liq - used.get(key, 0.0))
                    if volume is not None else float('inf'))
        remaining = o['base_size'] - o['filled_qty']
        qty = min(remaining, capacity)
        if qty < remaining:
            # a partial fill stays on the product's size increment (as Coinbase fills do), so what is held can
            # always be covered by exits on that increment
            inc = (self.products.get(o['product']) or {}).get('base_increment')
            if inc and inc == inc and inc > 0:
                qty = _snap(qty, inc, 'down')
        if qty <= DUST:
            o['why_not'] = 'bar volume used up'
            return False

        def limit_ok(price, side):
            hit = (bar['Low'] <= price * (1 - through)) if side == 'BUY' else (bar['High'] >= price * (1 + through))
            if hit:
                return True
            touch = (bar['Low'] <= price) if side == 'BUY' else (bar['High'] >= price)
            return touch and draw(o['client_order_id'], t) < s.virtual_touch_fill_prob * liq

        half = spread / 2 / 100
        slip = s.slippage_pct / 100
        if o['order_type'] == 'LIMIT' and o['side'] == 'BUY':
            gap_through = (ctx['prev_close'] is not None and ctx['prev_close'] == ctx['prev_close']
                           and ctx['prev_close'] > o['limit_price'] and bar['Open'] < o['limit_price'])
            if reopen or fast or gap_through or spread > s.virtual_max_spread_pct:
                o['why_not'] = ('reopen bar' if reopen else 'fast market' if fast or gap_through else 'wide spread')
                return False
            if limit_ok(o['limit_price'], 'BUY'):
                return self._fill(o, qty, o['limit_price'], s.maker_fee_pct, used, key)
            return False
        if o['order_type'] == 'LIMIT' and o['side'] == 'SELL':
            # a manual limit sell (manual.py; the CIP trader sells with brackets): a resting maker order
            if bar['High'] >= o['limit_price']:
                if reopen or fast or spread > s.virtual_max_spread_pct:
                    o['why_not'] = 'reopen bar' if reopen else 'fast market' if fast else 'wide spread'
                    return False
                if limit_ok(o['limit_price'], 'SELL'):
                    return self._fill(o, qty, o['limit_price'], s.maker_fee_pct, used, key)
            return False
        if o['order_type'] == 'BRACKET':
            if s.stop_on_close:     # stop_on_close (12/08): out on a closed 5 minute bar under the stop (12/04 ADA/NEAR
                # filled at a flash crash's low and were back 4% higher 10 minutes later); the hard backstop
                # stop_backstop_pct under it still acts
                sp = o['stop_price']
                bk = sp * (1 - s.stop_backstop_pct / 100) if s.stop_backstop_pct > 0 else 0
                if bk > 0 and bar['Low'] <= bk:
                    price = float(bar['Open']) if (reopen or bar['Open'] < bk) else float(bar['Low']) if fast else bk
                    return self._fill(o, qty, price * (1 - half - slip), s.taker_fee_pct, used, key)
                if bar['Close'] <= sp:
                    return self._fill(o, qty, float(bar['Close']) * (1 - half - slip), s.taker_fee_pct, used, key)
            elif bar['Low'] <= o['stop_price']:
                if reopen or bar['Open'] < o['stop_price']:
                    price = float(bar['Open'])
                elif fast:
                    price = float(bar['Low'])
                else:
                    price = o['stop_price']
                return self._fill(o, qty, price * (1 - half - slip), s.taker_fee_pct, used, key)
            if bar['High'] >= o['limit_price']:
                if reopen or fast or spread > s.virtual_max_spread_pct:
                    o['why_not'] = 'reopen bar' if reopen else 'fast market' if fast else 'wide spread'
                    return False
                if limit_ok(o['limit_price'], 'SELL'):
                    return self._fill(o, qty, o['limit_price'], s.maker_fee_pct, used, key)
            return False
        return False

    def _fill(self, o: dict, qty: float, price: float, fee_pct: float, used: dict | None = None, key=None) -> bool:
        value = qty * price
        fee = round(value * fee_pct / 100, 6)
        pos = self.state['positions']
        if o['side'] == 'BUY':
            self.state['cash'] -= value + fee
            pos[o['product']] = pos.get(o['product'], 0.0) + qty
        else:
            self.state['cash'] += value - fee
            pos[o['product']] = max(0.0, pos.get(o['product'], 0.0) - qty)
        done = o['filled_qty'] + qty
        avg = ((o['filled_price'] or 0) * o['filled_qty'] + price * qty) / done if done else price
        o.update(filled_qty=done, filled_price=avg, fee=o['fee'] + fee,
                 filled_at=self.clock().isoformat(timespec='seconds'))
        o.pop('why_not', None)
        if used is not None:
            used[key] = used.get(key, 0.0) + qty
        if done >= o['base_size'] * (1 - 1e-9) - DUST:
            o.update(status='FILLED', filled_qty=o['base_size'])
            return True
        return False

    # ---- orders ----

    def _reject(self, cid, why, code):
        raise BrokerError(f"{cid}: {why}", status=400, code=code, error_class='reject')

    def place(self, intent: dict) -> dict:
        """Place one order (an OrderIntent record). The same client_order_id twice returns the first order."""
        cid = intent['client_order_id']
        if cid in self.state['orders']:
            return {'order_id': self.state['orders'][cid]['order_id']}
        s = self.settings
        product, size = intent['product'], float(intent['base_size'])
        last = self.last_price(product)
        fail = draw('api', cid)
        if s.virtual_api_fail_pct and fail < s.virtual_api_fail_pct / 100 / 2:
            raise BrokerError(f"{cid}: rate limited (virtual)", status=429, code='RATE_LIMIT', error_class='rate')
        if size <= 0:
            self._reject(cid, 'order size must be above 0', 'INVALID_SIZE')
        facts = self.products.get(product)
        if facts:
            kind = {'BRACKET': 'LIMIT'}.get(intent['order_type'], intent['order_type'])
            check = {'client_order_id': cid, 'product_id': product, 'side': intent['side'], 'kind': kind,
                     'size': size, 'limit_price': intent.get('limit_price') if kind == 'LIMIT' else None,
                     'post_only': False}
            if intent['side'] == 'SELL' and intent['order_type'] == 'BRACKET':
                check['limit_price'] = None     # an exit's target is above the price by design: no band check
            try:
                product_rules.check_product_rules(check, facts, last, max_through_pct=s.virtual_max_through_pct)
            except api_base.BrokerError as error:
                self._reject(cid, str(error), error.code)
            adv = facts.get('volume_24h')
            if adv and adv == adv and size > adv * s.virtual_max_order_pct_adv / 100:
                self._reject(cid, f"size {size:.8g} over {s.virtual_max_order_pct_adv:g}% of the 24 h volume",
                             'ORDER_TOO_LARGE')
        if intent['side'] == 'BUY':
            # a market buy (a manual ticket's; the trader buys with limits) is checked at the last price, taker fee
            market = intent.get('limit_price') is None
            if market and last is None:
                self._reject(cid, f"no price for {product}", 'NO_PRICE')
            need = size * float(last if market else intent['limit_price']) * (
                1 + (s.taker_fee_pct if market else s.maker_fee_pct) / 100)
            if need > self.cash() + 0.01:
                self._reject(cid, f"insufficient cash ({self.cash():.2f} for {need:.2f})", 'INSUFFICIENT_FUND')
        else:
            free = self.positions().get(product, 0.0) - sum(o['base_size'] - o['filled_qty']
                                                            for o in self._open(product, 'SELL'))
            if size > free * (1 + 1e-9) + DUST:
                self._reject(cid, f"only {free:.8g} {product} free to sell, not {size:.8g}", 'INSUFFICIENT_FUND')
        if intent['order_type'] == 'MARKET' and last is None:
            self._reject(cid, f"no price for {product}", 'NO_PRICE')
        self.state['seq'] += 1
        o = {**intent, 'base_size': size, 'order_id': f"virtual-{self.state['seq']}", 'status': 'OPEN',
             'filled_qty': 0.0, 'filled_price': None, 'fee': 0.0,
             'placed_at': self.clock().isoformat(timespec='seconds'),
             'placed_utc': utc_of(self.clock()).isoformat(timespec='seconds')}
        self.state['orders'][cid] = o
        if last is not None:
            half = (self.books.get(product) or {}).get('spread_pct')
            half = (half if half is not None and half == half else s.virtual_spread_pct) / 2 / 100
            slip = s.slippage_pct / 100
            if intent['order_type'] == 'MARKET':
                self._fill(o, size, last * (1 - half - slip if intent['side'] == 'SELL' else 1 + half + slip),
                           s.taker_fee_pct)
            elif intent['order_type'] == 'LIMIT' and intent['side'] == 'BUY' and last <= o['limit_price']:
                self._fill(o, size, min(o['limit_price'], last * (1 + half)), s.taker_fee_pct)
            elif intent['order_type'] == 'LIMIT' and intent['side'] == 'SELL' and last >= o['limit_price']:
                # a manual limit sell at or under the price (manual.py): marketable, a taker at the bid
                self._fill(o, size, max(o['limit_price'], last * (1 - half)), s.taker_fee_pct)
            elif intent['order_type'] == 'BRACKET' and last <= o['stop_price']:
                self._fill(o, size, last * (1 - half - slip), s.taker_fee_pct)
            elif intent['order_type'] == 'BRACKET' and last >= o['limit_price']:
                self._fill(o, size, last * (1 - half), s.taker_fee_pct)
        self.save()
        if s.virtual_api_fail_pct and fail < s.virtual_api_fail_pct / 100:
            raise BrokerError(f"{cid}: timeout after sending (virtual): order state unknown", status=None,
                              code='TIMEOUT', error_class='infra', unknown=True)
        return {'order_id': o['order_id']}

    def order(self, cid: str, order_id: str | None = None) -> dict | None:
        o = self.state['orders'].get(cid)
        if o is None:
            return None
        return {k: o.get(k) for k in ('status', 'filled_qty', 'filled_price', 'fee')}

    def cancel(self, cid: str, order_id: str | None = None) -> None:
        o = self.state['orders'].get(cid)
        if o is None:
            raise BrokerError(f"{cid}: no such order", code='NOT_FOUND', error_class='reject')
        if o['status'] in OPEN_STATUSES:
            o['status'] = 'CANCELLED'
            self.save()

    # ---- product rules ----

    def size_step(self, product: str, price) -> float:
        inc = (self.products.get(product) or {}).get('base_increment')
        if inc and inc == inc and inc > 0:
            return float(inc)
        return planner.size_step(price or 0)

    def round_price(self, product: str, price: float, kind: str) -> float:
        """To the product's price tick when its facts are known (buys and stops down, sell targets up, as the
        Coinbase broker does); else open_crypto's 5 significant digits."""
        inc = (self.products.get(product) or {}).get('quote_increment')
        if inc and inc == inc and inc > 0:
            return _snap(price, inc, 'up' if kind == 'sell' else 'down')
        return px(price)

    def normalize(self, intent):
        """The intent on Coinbase's increments when the product's facts are known (what the ledger records)."""
        facts = self.products.get(intent.product)
        if not facts:
            return intent
        import dataclasses
        inc = facts.get('base_increment')
        change = {}
        if inc and inc == inc and inc > 0:
            change['base_size'] = _snap(intent.base_size, inc, 'down')
        if intent.limit_price is not None:
            change['limit_price'] = self.round_price(intent.product, intent.limit_price,
                                                     'buy' if intent.side == 'BUY' else 'sell')
        if intent.stop_price is not None:
            change['stop_price'] = self.round_price(intent.product, intent.stop_price, 'stop')
        return dataclasses.replace(intent, **change)

    def product_problem(self, product: str) -> str:
        p = self.products.get(product)
        if not p:
            return ''
        if p.get('trading_disabled') or p.get('status') not in (None, '', 'online'):
            return 'trading disabled'
        if p.get('cancel_only'):
            return 'cancel only'
        return ''
