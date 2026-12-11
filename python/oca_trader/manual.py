# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Manual trades (owner 11/20: "a manual trader that lets a human enter buys/sells and change existing orders", OSA's
manual trader carried over): tickets a person enters in the manual trade window that the trader places and works
for them, outside the CIP plan.

  BUY   a ladder of limit buys (1-9 tranches, or one market buy), with an optional exit plan for what fills: a stop
        and up to 9 sell targets (scale out). Targets with a stop are bracket orders (target + stop on Coinbase);
        targets alone are limit sells; a stop alone is watched by the trader (a market sell when the price is at
        or under it)
  SELL  a ladder of limit sells (or one market sell) of coins a manual ticket bought: never coins the CIP trader
        holds, never anything else in the account (the live own-coins rule), never more than the manual holding
        less what other tickets are selling

Manual trades are a person's own: they never count toward the trader's limits (orders per day, open positions,
exposure, AGBRF), are never flattened, and their P&L is not the trader's. The kill switch stops new manual buys
(sells and stops still work). While a coin has a working ticket or a manual holding, the CIP trader does not
enter it ("manual trade in this coin").

Files (<mode dir>/manual/, e.g. trading/coinbase/virtual/manual/):
  tickets/<id>.json            a ticket, written once by the window: {id, created, actor, product, side,
                               order_type, tranches [{price, size}], stop, targets [{price, size}], duration, note}
  tickets/<id>.cancel          cancel the ticket: its working orders are cancelled (a held coin stays held)
  tickets/<id>.change.<n>.json change the ticket: new tranches / stop / targets for what has not filled; the
                               working orders are cancelled and placed again at the new prices and sizes
  manual.jsonl                 the manual ledger (every ticket, order, fill, cancel and change, across days)
  status.json                  the tickets and the manual holdings now (the window reads it)

The trader works the tickets at the end of every cycle (and on `oca_trader manual`). Orders are good til
cancelled; a 'day' ticket's unfilled buys are cancelled when its ET day ends. Client order ids: ocm<id><leg>v<n>.
oca_prod's C++ trader (cpp/oca_trader/manual.h) works the same files the same way.
"""

from __future__ import annotations

import json
import os
import re
from pathlib import Path

from . import planner, strategy
from .ledger import DUST, OPEN_STATUSES, Ledger
from .virtual import BrokerError

SIDES = ('BUY', 'SELL')
ORDER_TYPES = ('LIMIT', 'MARKET')
DURATIONS = ('gtc', 'day')
MAX_TRANCHES = 9
FINAL = ('done', 'cancelled', 'refused', 'ended')
ID_RE = re.compile(r'^m[0-9]{12}[0-9a-f]{4}$')       # m + yymmddHHMMSS + 4 hex (the window makes it)


class TicketError(ValueError):
    pass


def _f(v):
    try:
        x = float(v)
    except (TypeError, ValueError):
        return None
    return x if x == x else None


def plan_of(doc: dict) -> dict:
    """The tradable part of a ticket or a change: tranches, order type, stop, targets."""
    return {'order_type': str(doc.get('order_type') or 'LIMIT').upper(),
            'tranches': [{'price': _f(t.get('price')), 'size': _f(t.get('size'))} for t in doc.get('tranches') or []],
            'stop': _f(doc.get('stop')),
            'targets': [{'price': _f(t.get('price')), 'size': _f(t.get('size'))} for t in doc.get('targets') or []]}


def problems(ticket: dict, plan: dict) -> list:
    """Why a ticket (with this plan) cannot be traded; [] = it can."""
    out = []
    if not ID_RE.match(str(ticket.get('id', ''))):
        out.append('bad ticket id %r' % ticket.get('id'))
    product = str(ticket.get('product', ''))
    if not re.fullmatch(r'[A-Z0-9]{1,15}-[A-Z]{2,5}', product):
        out.append('product %r is not a Coinbase product id like BTC-USD' % product)
    side = ticket.get('side')
    if side not in SIDES:
        out.append('side %r is not BUY or SELL' % side)
    if plan['order_type'] not in ORDER_TYPES:
        out.append('order type %r is not LIMIT or MARKET' % plan['order_type'])
    if ticket.get('duration', 'gtc') not in DURATIONS:
        out.append('duration %r is not gtc or day' % ticket.get('duration'))
    tr = plan['tranches']
    if not tr:
        out.append('no tranche to trade')
    if len(tr) > MAX_TRANCHES or len(plan['targets']) > MAX_TRANCHES:
        out.append('at most %d tranches and %d targets' % (MAX_TRANCHES, MAX_TRANCHES))
    if plan['order_type'] == 'MARKET' and len(tr) != 1:
        out.append('a market order is one tranche (scale with limit orders)')
    for i, t in enumerate(tr, 1):
        if not (t['size'] or 0) > 0:
            out.append('tranche %d: the size must be above 0' % i)
        if plan['order_type'] == 'LIMIT' and not (t['price'] or 0) > 0:
            out.append('tranche %d: a limit order needs a price' % i)
    for i, t in enumerate(plan['targets'], 1):
        if not (t['size'] or 0) > 0 or not (t['price'] or 0) > 0:
            out.append('target %d needs a price and a size above 0' % i)
    if plan['stop'] is not None and plan['stop'] <= 0:
        out.append('the stop must be above 0')
    if side == 'BUY' and plan['order_type'] == 'LIMIT' and tr:
        low = min((t['price'] or 0) for t in tr)
        if plan['stop'] is not None and plan['stop'] >= low:
            out.append('the stop must be under every buy price')
        high = max((t['price'] or 0) for t in tr)
        if any((t['price'] or 0) <= high for t in plan['targets']):
            out.append('every target must be over every buy price')
    if side == 'SELL' and (plan['targets']):
        out.append('a sell ticket has no targets (its tranches are the sells)')
    if side == 'SELL' and plan['stop'] is not None and plan['order_type'] == 'LIMIT' and tr and \
            plan['stop'] >= min((t['price'] or 0) for t in tr):
        out.append('the stop must be under every sell price')
    return out


def cid(tid: str, leg: str, version: int) -> str:
    return 'ocm%s%sv%d' % (tid[1:], leg, version)


def ticket_of(client_order_id: str) -> str:
    """The ticket id of one of its orders' client order id."""
    return 'm' + client_order_id[3:19] if client_order_id.startswith('ocm') else ''


class ManualTrader:
    def __init__(self, mode, settings, paths, broker, clock, bars_loader=None, kill=None):
        self.mode, self.settings, self.paths, self.broker, self.clock = mode, settings, paths, broker, clock
        self.bars_loader, self.kill = bars_loader, kill
        self.dir = Path(paths.mode_dir(mode)) / 'manual'
        self.tickets_dir = self.dir / 'tickets'
        self.ledger = Ledger(self.dir / 'manual.jsonl', clock=clock)

    # ---- reading ----

    def ticket_files(self) -> list:
        if not self.tickets_dir.is_dir():
            return []
        return sorted(p for p in self.tickets_dir.iterdir() if re.fullmatch(r'm[0-9a-f]{16}\.json', p.name))

    def tickets(self) -> dict:
        """id -> {'ticket': the file, 'status', 'plan', 'version', 'done_requests'} from the files and the ledger."""
        out = {}
        for p in self.ticket_files():
            try:
                doc = json.loads(p.read_text())
            except (OSError, ValueError):
                doc = {'id': p.stem}
            if not isinstance(doc, dict):
                doc = {'id': p.stem}
            doc['id'] = p.stem
            out[p.stem] = {'ticket': doc, 'status': 'new', 'plan': None, 'version': 0, 'requests': set(),
                           'warned_kill': False, 'refused_legs': set()}
        for r in self.ledger.records:
            t = out.get(r.get('ticket'))
            if t is None:
                continue
            ev = r['event']
            if ev == 'ticket':
                t['status'] = r['status']
                if 'plan' in r:
                    t['plan'], t['version'] = r['plan'], r.get('version', t['version'])
            elif ev == 'changed':
                t['plan'], t['version'] = r['plan'], r['version']
            elif ev == 'request_done':
                t['requests'].add(r['request'])
            elif ev == 'held_by_kill':
                t['warned_kill'] = True
            elif ev == 'rejected':
                t['refused_legs'].add(r.get('leg'))
        return out

    def products_in_use(self) -> set:
        """Coins a manual ticket is working or holds: the CIP trader keeps out of them."""
        st = self.ledger.state()
        busy = {p for p, h in st.held().items()}
        busy |= {o['product'] for o in st.open_orders()}
        for t in self.tickets().values():
            if t['status'] in ('new', 'active'):
                busy.add(str(t['ticket'].get('product', '')))
        return {p for p in busy if p}

    # ---- the work of one cycle ----

    def work(self) -> str:
        tickets = self.tickets()
        if not tickets and not self.ledger.records:
            return 'no manual tickets'
        now = self.clock()
        today = now.date().isoformat()
        # new tickets: accepted or refused
        for tid, t in tickets.items():
            if t['status'] != 'new':
                continue
            plan = plan_of(t['ticket'])
            why = problems(t['ticket'], plan)
            if why:
                self._ticket(tid, 'refused', reason='; '.join(why))
                t['status'] = 'refused'
            else:
                self._ticket(tid, 'active', plan=plan, version=1, product=t['ticket']['product'],
                             side=t['ticket']['side'])
                t.update(status='active', plan=plan, version=1)
        active = {tid: t for tid, t in tickets.items() if t['status'] == 'active'}
        st = self.ledger.state()
        products = sorted({t['ticket']['product'] for t in active.values()} | set(st.held())
                          | {o['product'] for o in st.open_orders()})
        prices = {}
        if products and self.bars_loader is not None:
            bars = {}
            for p in products:
                try:
                    df = self.bars_loader(p)
                except Exception:       # noqa: BLE001 - a coin without bars: its orders wait
                    continue
                if df is not None and len(df):
                    bars[p] = df
            self.broker.update(bars)
            for p, df in bars.items():
                last = strategy.reads(df).get('Intraday_Last')
                if last:
                    prices[p] = last
        self._sync()
        notes = []
        for tid in sorted(active):
            t = active[tid]
            try:
                notes.append(self._work_ticket(tid, t, prices, today))
            except BrokerError as error:
                self.ledger.append('error', ticket=tid, message=str(error)[:300], code=error.code)
                notes.append('%s: broker error %s' % (tid, error.code or error))
        self.write_status(prices)
        st = self.ledger.state()
        return 'manual: %d active ticket%s, holding %d coin%s%s' % (
            len(active), '' if len(active) == 1 else 's', len(st.held()), '' if len(st.held()) == 1 else 's',
            ('; ' + '; '.join(n for n in notes if n)) if any(notes) else '')

    def _work_ticket(self, tid, t, prices, today) -> str:
        tk, plan, version = t['ticket'], t['plan'], t['version']
        product, side = tk['product'], tk['side']
        # a cancel request
        if (self.tickets_dir / (tid + '.cancel')).exists() and 'cancel' not in t['requests']:
            for o in self._open(tid):
                self._cancel(o, 'ticket cancelled')
            self.ledger.append('request_done', ticket=tid, request='cancel')
            self._ticket(tid, 'cancelled')
            return '%s cancelled' % tid
        # change requests, in order
        for p in sorted(self.tickets_dir.glob(tid + '.change.*.json'), key=lambda x: _change_no(x.name)):
            name = p.name
            if name in t['requests']:
                continue
            try:
                doc = json.loads(p.read_text())
            except (OSError, ValueError):
                doc = None
            new = plan_of(doc) if isinstance(doc, dict) else None
            why = problems(tk, new) if new else ['the change file is not a JSON object']
            if why:
                self.ledger.append('change_refused', ticket=tid, request=name, reason='; '.join(why))
            else:
                for o in self._open(tid):
                    self._cancel(o, 'ticket changed')
                version += 1
                plan = new
                self.ledger.append('changed', ticket=tid, request=name, plan=plan, version=version)
                t.update(plan=plan, version=version)
            self.ledger.append('request_done', ticket=tid, request=name)
        # a day ticket ends with its ET day: its unfilled entries are cancelled
        if tk.get('duration') == 'day' and str(tk.get('created', ''))[:10] < today:
            for o in self._open(tid, 'entry' if side == 'BUY' else None):
                self._cancel(o, 'day ticket ended')
            if side == 'SELL' or not self._exits_wanted(plan) or self._remaining(tid, product) <= DUST:
                self._ticket(tid, 'ended')
                return '%s ended' % tid
        elif side == 'BUY':
            self._place_entries(tid, t, product, plan, version)
        else:
            self._place_sells(tid, t, product, plan, version)
        last = prices.get(product)
        if side == 'BUY':
            self._exits(tid, product, plan, version, last)
        elif plan['stop'] is not None and last is not None and last <= plan['stop']:
            self._software_stop(tid, product, plan, version, last,
                                sum(o['base_size'] - (o.get('filled_qty') or 0) for o in self._open(tid)))
        return self._finish(tid, t, product, side, plan, version)

    def _ladder(self, tid, plan, version, side) -> list:
        """(leg, size) of the plan's tranches: a change's ladder is for what has not filled yet (the filled part
        comes off the first tranches)."""
        purpose = 'entry' if side == 'BUY' else 'exit'
        before = self._filled(tid, purpose, below=version) if version > 1 else 0.0
        out = []
        for i, tr in enumerate(plan['tranches'], 1):
            size = tr['size']
            if before > DUST:
                cut = min(before, size)
                size -= cut
                before -= cut
            if size > DUST:
                out.append(('%s%d' % ('b' if side == 'BUY' else 's', i), size))
        return out

    def _pending(self, tid, t, plan, version, side) -> list:
        orders = self.ledger.state().orders
        return [(leg, size) for leg, size in self._ladder(tid, plan, version, side)
                if cid(tid, leg, version) not in orders and leg + 'v%d' % version not in t['refused_legs']]

    def _place_entries(self, tid, t, product, plan, version):
        pending = self._pending(tid, t, plan, version, 'BUY')
        if not pending:
            return
        if self.kill is not None and self.kill.tripped():
            if not t['warned_kill']:
                self.ledger.append('held_by_kill', ticket=tid, reason=self.kill.reason())
                t['warned_kill'] = True
            return
        prices = {('b%d' % i): tr['price'] for i, tr in enumerate(plan['tranches'], 1)}
        for leg, size in pending:
            intent = planner.OrderIntent(product, leg, 'BUY', plan['order_type'], size, cid(tid, leg, version),
                                         limit_price=prices[leg] if plan['order_type'] == 'LIMIT' else None,
                                         purpose='entry')
            self._place(tid, t, leg, version, intent)

    def _place_sells(self, tid, t, product, plan, version):
        pending = self._pending(tid, t, plan, version, 'SELL')
        if not pending:
            return
        st = self.ledger.state()
        held = st.held().get(product)
        free = (held.qty if held else 0.0) - sum(o['base_size'] - (o.get('filled_qty') or 0)
                                                  for o in st.open_orders(product) if o['side'] == 'SELL')
        prices = {('s%d' % i): tr['price'] for i, tr in enumerate(plan['tranches'], 1)}
        for leg, size in pending:
            if size > free * (1 + 1e-9) + DUST:
                self.ledger.append('rejected', ticket=tid, leg=leg + 'v%d' % version, product=product,
                                   code='NOT_MANUAL_COINS',
                                   message='only %.8g %s bought by manual tickets is free to sell, not %.8g'
                                           % (max(free, 0.0), product, size))
                t['refused_legs'].add(leg + 'v%d' % version)
                continue
            intent = planner.OrderIntent(product, leg, 'SELL', plan['order_type'], size, cid(tid, leg, version),
                                         limit_price=prices[leg] if plan['order_type'] == 'LIMIT' else None,
                                         purpose='exit')
            if self._place(tid, t, leg, version, intent):
                free -= size

    def _exits_wanted(self, plan) -> bool:
        return bool(plan['targets']) or plan['stop'] is not None

    def _exits(self, tid, product, plan, version, last):
        """The exit plan for what the ticket's buys filled: brackets (targets + stop), limit sells (targets) or the
        watched stop; placed again (next exit version) when more fills came or the plan changed."""
        if not self._exits_wanted(plan):
            return
        remaining = self._remaining(tid, product)
        if remaining <= DUST:
            return
        if plan['stop'] is not None and last is not None and last <= plan['stop'] and \
                not any(o['order_type'] == 'BRACKET' for o in self._open(tid, 'exit')):
            self._software_stop(tid, product, plan, version, last, remaining)
            return
        if not plan['targets']:
            return                          # a stop alone is watched (above), nothing rests
        open_x = self._open(tid, 'exit')
        covered = sum(o['base_size'] - (o.get('filled_qty') or 0) for o in open_x)
        if open_x and abs(covered - remaining) <= 1e-6 * remaining and \
                all(_pversion(o['client_order_id']) == version for o in open_x):
            return
        for o in open_x:
            self._cancel(o, 'exits resized')
        self._sync()
        if self._open(tid, 'exit'):
            return                          # a cancel still pending: next cycle
        remaining = self._remaining(tid, product)
        mine = [o for o in self.ledger.state().orders.values() if ticket_of(o['client_order_id']) == tid]
        xv = 1 + max([_xversion(o['client_order_id']) for o in mine if o['leg'].startswith('x')], default=0)
        left = remaining
        otype = 'BRACKET' if plan['stop'] is not None else 'LIMIT'
        for j, tg in enumerate(plan['targets'], 1):
            if left <= DUST:
                break
            size = min(tg['size'], left) if j < len(plan['targets']) else left
            leg = 'x%d' % j
            intent = planner.OrderIntent(product, leg, 'SELL', otype, size, cid(tid, leg, version) + 'x%d' % xv,
                                         limit_price=tg['price'], stop_price=plan['stop'] if otype == 'BRACKET' else None,
                                         purpose='exit')
            if self._place(tid, None, leg, version, intent):
                left -= size

    def _software_stop(self, tid, product, plan, version, last, qty):
        """The price is at or under a stop no bracket rests for: cancel the ticket's sells, sell the rest at market."""
        if qty <= DUST or any(o['leg'] == 'st' for o in self._open(tid)):
            return
        for o in self._open(tid):
            self._cancel(o, 'stop hit at %s' % last)
        self._sync()
        if self._open(tid):
            return                          # a cancel still pending: next cycle
        mine = [o for o in self.ledger.state().orders.values() if ticket_of(o['client_order_id']) == tid]
        n = 1 + sum(1 for o in mine if o['leg'] == 'st')
        self.ledger.append('stopped', ticket=tid, product=product, price=last, stop=plan['stop'])
        intent = planner.OrderIntent(product, 'st', 'SELL', 'MARKET', qty, cid(tid, 'st', version) + 's%d' % n,
                                     purpose='exit')
        self._place(tid, None, 'st', version, intent)

    def _finish(self, tid, t, product, side, plan, version) -> str:
        if self._open(tid) or self._pending(tid, t, plan, version, side):
            return ''
        if side == 'BUY' and self._exits_wanted(plan) and self._remaining(tid, product) > DUST:
            return ''
        if not any(ticket_of(c) == tid for c in self.ledger.state().orders):
            self._ticket(tid, 'refused', reason='no order could be placed (the rejected lines say why)')
            return '%s refused' % tid
        self._ticket(tid, 'done')
        return '%s done' % tid

    # ---- numbers of one ticket ----

    def _open(self, tid, purpose=None) -> list:
        return [o for o in self.ledger.state().open_orders(purpose=purpose) if ticket_of(o['client_order_id']) == tid]

    def _filled(self, tid, purpose, below=None) -> float:
        return sum((o.get('filled_qty') or 0.0 for o in self.ledger.state().orders.values()
                    if ticket_of(o['client_order_id']) == tid and o['purpose'] == purpose
                    and (below is None or _pversion(o['client_order_id']) < below)), 0.0)

    def _remaining(self, tid, product) -> float:
        """A buy ticket's coins still held: its filled buys less its filled sells, at most the manual holding (a
        sell ticket may have sold some of them)."""
        h = self.ledger.state().held().get(product)
        return max(0.0, min(self._filled(tid, 'entry') - self._filled(tid, 'exit'), h.qty if h else 0.0))

    # ---- broker calls, each recorded ----

    def _place(self, tid, t, leg, version, intent) -> bool:
        intent = self.broker.normalize(intent)
        if intent.base_size <= DUST:
            return False
        try:
            res = self.broker.place(intent.record())
        except BrokerError as error:
            if getattr(error, 'error_class', '') != 'reject':
                raise
            self.ledger.append('rejected', ticket=tid, leg=leg + 'v%d' % version, product=intent.product,
                               code=error.code, message=str(error)[:300])
            if t is not None:
                t['refused_legs'].add(leg + 'v%d' % version)
            return False
        self.ledger.append('placed', ticket=tid, intent=intent.record(), order_id=(res or {}).get('order_id'),
                           version=version)
        self._sync()
        return True

    def _cancel(self, order, reason):
        self.broker.cancel(order['client_order_id'], order.get('order_id'))
        self.ledger.append('cancel_requested', ticket=ticket_of(order['client_order_id']),
                           client_order_id=order['client_order_id'], product=order['product'], reason=reason)
        d = self.broker.order(order['client_order_id'], order.get('order_id'))
        if d and d.get('status') != order['status']:
            self.ledger.append('status', client_order_id=order['client_order_id'], product=order['product'], **d)

    def _sync(self):
        for o in self.ledger.state().open_orders():
            d = self.broker.order(o['client_order_id'], o.get('order_id'))
            if not d:
                continue
            if d.get('status') != o['status'] or (d.get('filled_qty') or 0) != (o.get('filled_qty') or 0):
                self.ledger.append('status', client_order_id=o['client_order_id'], product=o['product'], **d)

    def _ticket(self, tid, status, **data):
        self.ledger.append('ticket', ticket=tid, status=status, **data)

    # ---- the window's view ----

    def write_status(self, prices=None) -> Path:
        prices = prices or {}
        st = self.ledger.state()
        out = {'time': self.clock().isoformat(timespec='seconds'), 'mode': self.mode, 'tickets': [],
               'holdings': {p: {'qty': round(h.qty, 10), 'avg_cost': round(h.avg_cost, 10), 'last': prices.get(p)}
                            for p, h in sorted(st.held().items())}}
        for tid, t in sorted(self.tickets().items()):
            mine = [o for o in st.orders.values() if ticket_of(o['client_order_id']) == tid]
            out['tickets'].append({
                'id': tid, 'status': t['status'], 'product': t['ticket'].get('product'), 'side': t['ticket'].get('side'),
                'version': t['version'], 'plan': t['plan'] or plan_of(t['ticket']), 'note': t['ticket'].get('note', ''),
                'created': t['ticket'].get('created'), 'duration': t['ticket'].get('duration', 'gtc'),
                'bought': round(self._filled(tid, 'entry'), 10), 'sold': round(self._filled(tid, 'exit'), 10),
                'orders': [{k: o.get(k) for k in ('client_order_id', 'leg', 'side', 'order_type', 'base_size', 'limit_price',
                                                   'stop_price', 'status', 'filled_qty', 'filled_price')} for o in mine
                           if o['status'] in OPEN_STATUSES or (o.get('filled_qty') or 0) > 0],
                'reason': next((r.get('reason') for r in reversed(self.ledger.records)
                                if r.get('ticket') == tid and r['event'] == 'ticket' and r.get('reason')), '')})
        p = self.dir / 'status.json'
        self.dir.mkdir(parents=True, exist_ok=True)
        tmp = p.with_suffix('.json.tmp')
        tmp.write_text(json.dumps(out, indent=1, default=str) + '\n')
        os.replace(tmp, p)
        return p


def _change_no(name: str) -> int:
    m = re.search(r'\.change\.(\d+)\.json$', name)
    return int(m.group(1)) if m else 0


def _pversion(c: str) -> int:
    """The plan version of a manual order's client id (ocm<id><leg>v<n>[x<m>|s<m>])."""
    m = re.search(r'v(\d+)', c[19:])
    return int(m.group(1)) if m else 0


def _xversion(c: str) -> int:
    m = re.search(r'v\d+x(\d+)$', c)
    return int(m.group(1)) if m else 0
