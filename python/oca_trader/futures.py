# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Coinbase US futures for the short side (owner 11/18: "add for shorting through futures"; Coinbase only). Spot stays
long only; a short plan is a futures short. DEV trades it on the virtual futures broker only.

  contract_for(spot, futures)   the contract a spot plan shorts: the coin's perpetual (expiry after 2080, funded
                                hourly) when there is one, else the dated contract with the most open interest that
                                expires more than 3 days out (never one about to expire: no roll inside a day trade)
  contracts(notional, price, f) whole contracts for a dollar size (rounded down)
  margin(...)                   the margin a short needs: the OVERNIGHT short rate always (the stricter one; the
                                trader may hold past the intraday window)
  liquidation(...)              the price where the posted margin is used up to the maintenance part (an estimate:
                                Coinbase sets the real one; maintenance taken as MAINT_FRACTION of the initial)
  stop_ok(...)                  the plan's stop must sit well inside liquidation: at most STOP_INSIDE of the way
  funding(...)                  the funding a short pays (+) or earns (-) over some hours at the current rate
"""

from __future__ import annotations

import datetime
import math

MAINT_FRACTION = 0.8
STOP_INSIDE = 0.5
MIN_DAYS_TO_EXPIRY = 3


def contract_for(spot_product: str, futures: list, now=None):
    root = spot_product.split('-')[0].upper()
    now = now or datetime.datetime.now(datetime.timezone.utc)
    mine = [f for f in futures if (f.get('root') or '').upper() == root and not f.get('trading_disabled')]
    perps = [f for f in mine if f.get('perpetual')]
    if perps:
        return max(perps, key=lambda f: f.get('open_interest') or 0)
    dated = []
    for f in mine:
        try:
            exp = datetime.datetime.fromisoformat(f['expiry'].replace('Z', '+00:00'))
        except (KeyError, ValueError):
            continue
        if exp - now > datetime.timedelta(days=MIN_DAYS_TO_EXPIRY):
            dated.append(f)
    return max(dated, key=lambda f: f.get('open_interest') or 0) if dated else None


def contracts(notional: float, price: float, f: dict) -> int:
    size = f.get('contract_size') or 0
    if not (price > 0 and size > 0):
        return 0
    return int(math.floor(notional / (price * size) + 1e-9))


def notional(n: int, price: float, f: dict) -> float:
    return n * price * (f.get('contract_size') or 0)


def margin_rate(f: dict, side: str = 'short') -> float:
    r = f.get('overnight_%s_margin' % side)
    if r is None or r != r:
        r = f.get('intraday_%s_margin' % side)
    return r if r is not None and r == r else 1.0


def margin(n: int, price: float, f: dict, side: str = 'short') -> float:
    return notional(n, price, f) * margin_rate(f, side)


def liquidation(entry: float, f: dict, side: str = 'short') -> float:
    """A short is liquidated when the price rises by about margin_rate x MAINT_FRACTION (a long, falls)."""
    move = margin_rate(f, side) * MAINT_FRACTION
    return entry * (1 + move) if side == 'short' else entry * (1 - move)


def stop_ok(entry: float, stop: float, f: dict, side: str = 'short') -> bool:
    liq = liquidation(entry, f, side)
    if side == 'short':
        return entry < stop <= entry + (liq - entry) * STOP_INSIDE
    return entry > stop >= entry - (entry - liq) * STOP_INSIDE


def funding(n: int, price: float, f: dict, hours: float, side: str = 'short') -> float:
    """Dollars paid (+) or earned (-): longs pay shorts when the rate is positive. Dated contracts: 0 (basis is in
    the price)."""
    rate = f.get('funding_rate')
    if not f.get('perpetual') or rate is None or rate != rate:
        return 0.0
    periods = hours * 3600 / (f.get('funding_interval_s') or 3600)
    paid_by_long = rate * notional(n, price, f) * periods
    return -paid_by_long if side == 'short' else paid_by_long
