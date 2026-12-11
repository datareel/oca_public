# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Append-only JSONL journal of one trading day ($OCA_DATA/trading/coinbase/<mode>/<date>.jsonl).

Every intent, risk refusal, place / cancel, status change, fill, error and kill is one line. The file is
the audit trail and the source of "what the trader owns": coins it didn't buy are never touched.
Quantities are coins (fractional); fees are dollars and count in the P&L.
"""

from __future__ import annotations

import datetime
import json
from dataclasses import dataclass, field
from pathlib import Path

OPEN_STATUSES = ('PLACED', 'PENDING', 'OPEN', 'QUEUED')
DONE_STATUSES = ('FILLED', 'CANCELLED', 'EXPIRED', 'FAILED')
DUST = 1e-9          # coins: a remainder this small is nothing


@dataclass
class Holding:
    """What the trader holds in one coin today, from its own fills."""
    bought: float = 0.0
    cost: float = 0.0
    sold: float = 0.0
    proceeds: float = 0.0
    fees: float = 0.0

    @property
    def qty(self) -> float:
        q = self.bought - self.sold
        return q if q > DUST * max(1.0, self.bought) else 0.0

    @property
    def avg_cost(self) -> float:
        return self.cost / self.bought if self.bought else 0.0

    @property
    def realized(self) -> float:
        """Closed part of the trade, all of today's fees included."""
        return self.proceeds - self.avg_cost * self.sold - self.fees


@dataclass
class DayState:
    """The ledger folded into the numbers the trader and the risk checks need."""
    orders: dict = field(default_factory=dict)           # client_order_id -> order record
    holdings: dict = field(default_factory=dict)         # product -> Holding
    entry_modes: dict = field(default_factory=dict)      # product -> entry mode (fixed once chosen)
    exit_modes: dict = field(default_factory=dict)       # product -> exit mode (only ever downgraded)
    exit_versions: dict = field(default_factory=dict)    # product -> version of the live exit orders
    stops: dict = field(default_factory=dict)            # product -> current stop price of the exits
    start_cash: float | None = None                      # account cash at the first cycle of the day
    placed: int = 0                                      # place + replace requests today
    error_streak: int = 0
    flattened: bool = False

    def open_orders(self, product: str | None = None, purpose: str | None = None) -> list[dict]:
        return [o for o in self.orders.values() if o['status'] in OPEN_STATUSES
                and (product is None or o['product'] == product) and (purpose is None or o['purpose'] == purpose)]

    def held(self) -> dict:
        return {p: h for p, h in self.holdings.items() if h.qty > 0}

    def working_buy_cost(self) -> float:
        return sum((o['base_size'] - (o.get('filled_qty') or 0)) * (o.get('limit_price') or 0)
                   for o in self.open_orders(purpose='entry'))

    def exposure(self, prices: dict | None = None) -> float:
        """Open positions at the last price (else cost) plus the working buys."""
        prices = prices or {}
        held = sum(h.qty * (prices.get(p) or h.avg_cost) for p, h in self.held().items())
        return held + self.working_buy_cost()

    def day_pnl(self, prices: dict | None = None) -> float:
        prices = prices or {}
        realized = sum(h.realized for h in self.holdings.values())
        unrealized = sum(h.qty * ((prices.get(p) or h.avg_cost) - h.avg_cost) for p, h in self.held().items())
        return realized + unrealized

    def fees(self) -> float:
        return sum(h.fees for h in self.holdings.values())

    def products_traded(self) -> set:
        return {o['product'] for o in self.orders.values() if o['purpose'] == 'entry'}


class Ledger:
    def __init__(self, path: Path, clock=None):
        self.path = Path(path)
        self.clock = clock or datetime.datetime.now
        self.records: list[dict] = []
        if self.path.exists():
            for line in self.path.read_text().splitlines():
                line = line.strip()
                if line:
                    try:
                        self.records.append(json.loads(line))
                    except ValueError:
                        continue      # a torn last line from a crash: skip it, the rest still counts

    def append(self, event: str, **data) -> dict:
        record = {'time': self.clock().isoformat(timespec='seconds'), 'event': event, **data}
        self.path.parent.mkdir(parents=True, exist_ok=True)
        with open(self.path, 'a') as f:
            f.write(json.dumps(record, default=str) + '\n')
            f.flush()
        self.records.append(record)
        return record

    def state(self) -> DayState:
        s = DayState()
        for r in self.records:
            ev = r['event']
            if ev == 'start_of_day' and s.start_cash is None:
                s.start_cash = r.get('cash')
            elif ev == 'entry_mode':
                s.entry_modes.setdefault(r['product'], r['mode'])
            elif ev == 'exit_mode':
                s.exit_modes[r['product']] = r['mode']
            elif ev == 'placed':
                o = dict(r['intent'])
                o.update(status='PLACED', filled_qty=0.0, filled_price=None, fee=0.0, order_id=r.get('order_id'))
                s.orders[o['client_order_id']] = o
                s.placed += 1
                if o['purpose'] == 'exit':
                    s.exit_versions[o['product']] = r.get('version', 1)
                    if o.get('stop_price') is not None:
                        s.stops[o['product']] = o['stop_price']
            elif ev == 'replaced':
                o = s.orders.get(r['client_order_id'])
                if o:
                    o.update({k: v for k, v in r.items() if k in ('limit_price', 'stop_price', 'base_size')})
                    if o['purpose'] == 'exit' and r.get('stop_price') is not None:
                        s.stops[o['product']] = r['stop_price']
                s.placed += 1
            elif ev == 'stop_moved':
                s.stops[r['product']] = r['stop_price']
            elif ev == 'status':
                o = s.orders.get(r['client_order_id'])
                if o:
                    self._apply_fill(s, o, r)
            elif ev == 'error':
                s.error_streak += 1
            elif ev == 'cycle_ok':
                s.error_streak = 0
            elif ev == 'flattened':
                s.flattened = True
        return s

    @staticmethod
    def _apply_fill(s: DayState, o: dict, r: dict) -> None:
        """Book the newly filled coins (and fee) of a status update into the product's holding.
        filled_qty / filled_price / fee are the order's totals so far (average price)."""
        new_qty = float(r.get('filled_qty') or 0)
        old_qty = float(o.get('filled_qty') or 0)
        price = r.get('filled_price')
        new_fee, old_fee = float(r.get('fee') or 0), float(o.get('fee') or 0)
        delta = new_qty - old_qty
        if delta > 0 and price is not None:
            value = new_qty * float(price) - old_qty * float(o.get('filled_price') or 0)
            h = s.holdings.setdefault(o['product'], Holding())
            if o['side'] == 'BUY':
                h.bought += delta
                h.cost += value
            else:
                h.sold += delta
                h.proceeds += value
            h.fees += max(0.0, new_fee - old_fee)
        o.update(status=r.get('status', o['status']), filled_qty=max(new_qty, old_qty),
                 filled_price=price if price is not None else o.get('filled_price'), fee=max(new_fee, old_fee))
