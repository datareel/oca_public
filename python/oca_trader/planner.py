# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Day trade rows + strategy -> order intents (Coinbase Advanced Trade orders). Pure functions, no I/O."""

from __future__ import annotations

import hashlib
import math
import re
from dataclasses import asdict, dataclass

from . import strategy
from .strategy import num, px, truthy

MAX_CLIENT_ID = 64
STABLECOINS = {'USDT', 'USDC', 'DAI', 'PYUSD', 'USDS', 'FDUSD', 'TUSD', 'GUSD', 'USDP', 'EURC', 'PAX', 'RLUSD',
               'USD1', 'USDE', 'FRAX', 'LUSD', 'BUSD', 'GYEN', 'EUROC'}
# Wrapped, staked and pegged tokens: they track another asset, so they are not separate trades
WRAPPED = {'WBTC', 'CBBTC', 'TBTC', 'WETH', 'CBETH', 'STETH', 'WSTETH', 'RETH', 'LSETH', 'METH', 'MSOL', 'JITOSOL',
           'BSOL', 'CBSOL', 'JUPSOL', 'PAXG', 'XAUT', 'WAXL', 'WCFG', 'WLUNA', 'WAMPL'}


@dataclass
class OrderIntent:
    """One Coinbase order the trader wants to place, with the bookkeeping the ledger needs."""
    product: str
    leg: str                    # b1 b2 b3 (buy chunks), x1..x4 (bracket exits), fl (flatten)
    side: str                   # BUY / SELL
    order_type: str             # LIMIT / BRACKET (limit sell + stop trigger) / MARKET
    base_size: float            # coins
    client_order_id: str
    limit_price: float | None = None
    stop_price: float | None = None
    purpose: str = 'entry'      # entry / exit / flatten

    def to_coinbase(self) -> dict:
        """The create_order request body of the Coinbase Advanced Trade API (good til cancelled)."""
        size = fmt_size(self.base_size)
        if self.order_type == 'MARKET':
            config = {'market_market_ioc': {'base_size': size}}
        elif self.order_type == 'BRACKET':
            config = {'trigger_bracket_gtc': {'base_size': size, 'limit_price': fmt_price(self.limit_price),
                                              'stop_trigger_price': fmt_price(self.stop_price)}}
        else:
            config = {'limit_limit_gtc': {'base_size': size, 'limit_price': fmt_price(self.limit_price),
                                          'post_only': False}}
        return {'client_order_id': self.client_order_id, 'product_id': self.product, 'side': self.side,
                'order_configuration': config}

    def record(self) -> dict:
        return asdict(self)


def fmt_price(value) -> str:
    v = float(value)
    return f"{v:.12f}".rstrip('0').rstrip('.') if v < 1 else f"{v:.6g}" if v < 1e6 else f"{v:.2f}"


def fmt_size(value) -> str:
    return f"{float(value):.8f}".rstrip('0').rstrip('.')


def size_decimals(price: float) -> int:
    """Decimals of a coin quantity so one step is worth about a tenth of a cent: BTC 8, SOL 6, PEPE 0."""
    if not price or price <= 0:
        return 8
    return max(0, min(8, math.ceil(math.log10(price * 1000))))


def size_step(price: float) -> float:
    """The default coin quantity step (virtual, without product facts): see size_decimals. Live orders use the product's base_increment."""
    return 10.0 ** -size_decimals(price)


def round_down(qty: float, step: float) -> float:
    return round(math.floor(qty / step + 1e-9) * step, 10) if qty > 0 else 0.0


def client_order_id(day, product: str, leg: str) -> str:
    """'oca' + yymmdd + coin + leg: the same order always gets the same id, so a re-run can't duplicate it."""
    clean = re.sub(r'[^A-Z0-9]', '', product.upper().split('-')[0])
    cid = f"oca{day:%y%m%d}{clean}{leg}"
    if len(cid) > MAX_CLIENT_ID:
        cid = f"oca{day:%y%m%d}{hashlib.sha1(cid.encode()).hexdigest()}"[:MAX_CLIENT_ID]
    return cid


def eligible(row: dict, settings, weekend: bool = False) -> str:
    """'' when the pick may be traded, else the reason it is skipped (the trader universe gates)."""
    product = str(row.get('Product', '')).upper()
    base = product.split('-')[0]
    score = num(row.get('Day_Trade_Score')) or 0
    rank = num(row.get('Volume_Rank'))
    spread = num(row.get('Spread_Pct'))
    depth = [num(row.get('Bid_Depth_2pct')), num(row.get('Ask_Depth_2pct'))]
    if product in settings.symbol_denylist:
        return 'on the deny list'
    if base in STABLECOINS or base in WRAPPED:
        return 'stablecoin or wrapped token'
    if weekend and not settings.weekend_trading:
        return 'weekend trading is off'
    if score < settings.min_day_trade_score and row.get('Model') != 'ai_trader':   # an AI plan row: its own pick
        return f"day trade score {score:.0f} under {settings.min_day_trade_score:.0f}"
    if rank is None or rank > settings.max_volume_rank:
        return f"not in the top {settings.max_volume_rank} by 24h volume" + ('' if rank is None else f" (#{rank:.0f})")
    if spread is None or spread > settings.max_spread_pct:
        return 'no order book' if spread is None else f"spread {spread:.2f}% over {settings.max_spread_pct}%"
    if None in depth or min(depth) < settings.min_depth_usd:
        return 'no order book' if None in depth else \
            f"book depth ${min(depth):,.0f} under ${settings.min_depth_usd:,.0f} within 2%"
    if row.get('Direction') == 'Bearish':
        return 'direction is bearish'
    if not strategy.buy_levels(row, strategy.FULL):
        return 'no buy / stop levels'
    if settings.min_target_net_pct > 0:     # the fee floor (11/30): Target 1 must pay the round trip and leave the edge
        bs, t1 = num(row.get('Buy_Start')), num(row.get('Sell_Target_1'))
        need = settings.maker_fee_pct + settings.taker_fee_pct + settings.min_target_net_pct
        if bs is None or t1 is None or bs <= 0:
            return 'no Target 1 to check against the fees'
        gain = 100 * (t1 / bs - 1)
        if gain < need:
            return f"Target 1 {gain:.2f}% over the buy, under the fees + edge {need:.2f}%"
    return ''


def size_factor(row: dict) -> float:
    """The plan's size factor (0.5 on weekends), 1 when missing."""
    f = num(row.get('Size_Factor'))
    return f if f and 0 < f <= 1 else (0.5 if truthy(row.get('Weekend')) else 1.0)


def position_size(levels: list[float], stop: float, settings, factor: float = 1.0, fee_pct: float = 0.0,
                  step: float | None = None) -> float:
    """Coins for the full planned position: the loss to the stop (round trip fees included) and the cost
    both capped, times the size factor."""
    if not levels or stop is None:
        return 0.0
    avg = sum(levels) / len(levels)
    if avg <= stop or avg <= 0:
        return 0.0
    per_coin = (avg - stop) + avg * fee_pct / 100
    qty = min(settings.max_risk_per_trade / per_coin, settings.max_position_dollars / avg) * factor
    return round_down(qty, step or size_step(avg))


def split(total: float, parts: int, step: float) -> list[float]:
    """total coins in `parts` chunks, rounded down to the step, the remainder on the first chunk (no dust left)."""
    each = round_down(total / parts, step)
    chunks = [each] * parts
    chunks[0] = float(f"{total - each * (parts - 1):.10g}")
    return chunks


def entry_intents(row: dict, mode: str, settings, day, fee_pct: float = 0.0,
                  step: float | None = None) -> list[OrderIntent]:
    """The buy chunks of an entry mode, sized for the whole position. Empty when nothing fits."""
    product = str(row['Product']).upper()
    levels = strategy.buy_levels(row, mode)
    stop = num(row.get('Stop_Exit'))
    step = step or size_step(levels[0]) if levels else None
    factor = size_factor(row) if getattr(settings, 'use_plan_size_factor', True) else 1.0
    total = position_size(levels, stop, settings, factor, fee_pct, step)
    if total <= 0:
        return []
    out = []
    for i, (price, qty) in enumerate(zip(levels, split(total, len(levels), step)), start=1):
        if qty > 0 and qty * price >= settings.min_order_dollars:
            leg = f"b{i}"
            out.append(OrderIntent(product, leg, 'BUY', 'LIMIT', qty, client_order_id(day, product, leg),
                                   limit_price=price))
    return out


def exit_intents(product: str, qty: float, levels: dict, mode: str, day, version: int = 1,
                 stop_price: float | None = None, min_order_dollars: float = 10.0,
                 cap: float | None = None, step: float | None = None, first: int = 1) -> list[OrderIntent]:
    """
    Bracket exits for `qty` coins held: per chunk, a limit sell at its target with a stop trigger under it.
    Ladder: a quarter at each target; split: half at Target 1 and half at Target 2; target1: all at
    Target 1. Chunks under min_order_dollars are merged. `cap` lowers every target above it. `first` is
    the first target still to sell at (the legs are named by target: x2 is Target 2). `version` makes new
    ids when the exits are re-placed.
    """
    stop = stop_price if stop_price is not None else num(levels.get('Stop_Exit'))
    tgts = strategy.targets(levels, mode)[max(1, first) - 1:]      # targets already sold at are skipped
    if qty <= 0 or not tgts or stop is None:
        return []
    if cap is not None:
        tgts = [min(t, px(cap)) for t in tgts]
    while len(tgts) > 1 and qty * tgts[0] / len(tgts) < min_order_dollars:
        tgts = tgts[:-1]
    out = []
    for i, (target, chunk) in enumerate(zip(tgts, split(qty, len(tgts), step or size_step(tgts[0]))),
                                        start=max(1, first)):
        out.append(OrderIntent(product, f"x{i}", 'SELL', 'BRACKET', chunk,
                               client_order_id(day, product, f"x{i}v{version}"), limit_price=px(target),
                               stop_price=px(stop), purpose='exit'))
    return out


def flatten_intent(product: str, qty: float, day, version: int = 1) -> OrderIntent:
    """Market sell of everything the trader holds in a coin (end of day, kill --flatten)."""
    return OrderIntent(product, 'fl', 'SELL', 'MARKET', qty, client_order_id(day, product, f"flv{version}"),
                       purpose='flatten')
