# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The TAM / FAM hold trader (owner 11/20: "let's start virtual trading on the PROD cores"; OSA's hold cores carried
over): each model's plan book (screeners/<model>/reports/<model>_plans.json, oca_hold/plans.py) followed on the
model's own virtual account (trading/coinbase/virtual_<model>/account.json, hold_virtual_cash), so its picks are
measured with Coinbase prices, spreads, slippage and fees instead of the plan book's own arithmetic.

A plan's full size is hold_plan_dollars at its issued price (coins, on the product's size step). After each model run
the trader brings every plan's holding to what the plan book says it holds (plan['held'] of the full size): it buys
the difference at market when the plan bought (entry, adds), sells it when the plan sold (sell points, TRIM, a stop,
a SELL warning, the time stop, the max hold), and sells everything when the plan closed. A move under
min_order_dollars waits; the kill switch holds buys (sells still go). Nothing here ever trades another model's or
the CIP trader's coins: each model has its own account.

Files (trading/coinbase/virtual_<model>/):
  account.json        the virtual account
  hold_book.json      each plan's coins: full size, held, bought, sold, cost, proceeds, fees, its orders
  <day>.jsonl         the day's ledger: hold_run, placed, status, refused, hold_ok
oca_prod's C++ trader (cpp/oca_trader/hold_trader.h, `oca_trader hold --model M`) does the same with the same files.
"""

from __future__ import annotations

import dataclasses
import json
import os
from pathlib import Path

from . import planner, strategy
from .ledger import DUST, Ledger
from .virtual import BrokerError, VirtualBroker

MODELS = ('tam', 'fam')
ACTIVE = ('WAITING', 'OPEN')


def mode_of(model: str) -> str:
    return 'virtual_' + model


def plans_file(data_dir, model) -> Path:
    return Path(data_dir) / 'screeners' / model / 'reports' / ('%s_plans.json' % model)


class HoldTrader:
    def __init__(self, model, settings, paths, clock, bars_loader=None, kill=None, broker=None):
        if model not in MODELS:
            raise ValueError('model must be tam or fam, not %r' % model)
        self.model, self.paths, self.clock, self.bars_loader, self.kill = model, paths, clock, bars_loader, kill
        self.settings = dataclasses.replace(settings, virtual_cash=settings.hold_virtual_cash)
        self.mode = mode_of(model)
        self.dir = Path(paths.mode_dir(self.mode))
        self.broker = broker or VirtualBroker(self.dir / 'account.json', self.settings, clock)
        self.now = clock()
        self.ledger = Ledger(self.dir / ('%s.jsonl' % self.now.date().isoformat()), clock=clock)
        self.book_path = self.dir / 'hold_book.json'

    # ---- the book ----

    def load_book(self) -> dict:
        try:
            d = json.loads(self.book_path.read_text())
        except (OSError, ValueError):
            return {}
        return d if isinstance(d, dict) else {}

    def save_book(self, book: dict) -> None:
        self.dir.mkdir(parents=True, exist_ok=True)
        tmp = self.book_path.with_suffix('.json.tmp')
        tmp.write_text(json.dumps(book, indent=1, sort_keys=True, default=str) + '\n')
        os.replace(tmp, self.book_path)

    def plans(self) -> dict:
        """id -> plan: the active plans and the closed ones (newest first in the book)."""
        try:
            d = json.loads(plans_file(self.paths.data_dir, self.model).read_text())
        except (OSError, ValueError):
            return {}
        out = {}
        for p in (d.get('active') or {}).values():
            if isinstance(p, dict) and p.get('id'):
                out[p['id']] = p
        for p in d.get('closed') or []:
            if isinstance(p, dict) and p.get('id') and p['id'] not in out:
                out[p['id']] = p
        return out

    # ---- one run ----

    def run(self) -> str:
        plans = self.plans()
        book = self.load_book()
        ids = sorted(set(plans) | {k for k, v in book.items() if v.get('held', 0) > DUST})
        work = [i for i in ids if i in book or (plans.get(i, {}).get('status') in ACTIVE)]
        products = sorted({(plans.get(i) or book.get(i) or {}).get('product') for i in work} - {None})
        bars = {}
        if products and self.bars_loader is not None:
            for p in products:
                try:
                    df = self.bars_loader(p)
                except Exception:              # noqa: BLE001 - no bars: that coin waits
                    continue
                if df is not None and len(df):
                    bars[p] = df
        self.broker.update(bars)
        prices = {}
        for p, df in bars.items():
            last = strategy.reads(df).get('Intraday_Last')
            if last:
                prices[p] = last
        if not any(r['event'] == 'hold_run' for r in self.ledger.records):
            self.ledger.append('hold_run', model=self.model, cash=self.broker.total_cash())
        moved = []
        for pid in work:
            plan = plans.get(pid)
            entry = book.get(pid)
            note = self._follow(pid, plan, entry, book, prices)
            if note:
                moved.append(note)
        self.save_book(book)
        held = {k: v for k, v in book.items() if v.get('held', 0) > DUST}
        value = sum((v['held'] * prices.get(v['product'], v['cost'] / v['bought'] if v['bought'] else 0.0)
                     for v in held.values()), 0.0)
        self.ledger.append('hold_ok', plans=len(held), cash=round(self.broker.total_cash(), 2), value=round(value, 2))
        return '%s hold trader: %d plan%s held, cash %.2f, held %.2f%s' % (
            self.model.upper(), len(held), '' if len(held) == 1 else 's', self.broker.total_cash(), value,
            ('; ' + '; '.join(moved)) if moved else '')

    def _follow(self, pid, plan, entry, book, prices) -> str:
        product = (plan or entry or {}).get('product')
        price = prices.get(product)
        now_iso = self.now.isoformat(timespec='seconds')
        # an AI policy core's plan (oca_cores/agent.py write_hold_plans, 11/27; oca_prod effd035): its own dollars (at the
        # price now), stop and target; the model's plans have none of these and follow the plan book as before
        aid = plan.get('ai_dollars') if plan else None
        ai = isinstance(aid, (int, float)) and not isinstance(aid, bool) and aid > 0
        if ai and entry is None:
            if price is None:
                return ''
            full = planner.round_down(aid / price, self.broker.size_step(product, price))
            if full <= 0:
                return ''
            entry = book[pid] = {'product': product, 'full': full, 'held': 0.0, 'bought': 0.0, 'sold': 0.0,
                                 'cost': 0.0, 'proceeds': 0.0, 'fees': 0.0, 'orders': 0, 'opened': now_iso,
                                 'closed': None, 'ai_dollars': aid}
        if ai and price is not None and entry.get('ai_dollars') is not None and \
                abs(float(entry['ai_dollars']) - aid) > 0.005:          # resized
            entry['full'] = planner.round_down(aid / price, self.broker.size_step(product, price))
            entry['ai_dollars'] = aid
        if ai and price is not None and not entry.get('exit_reason'):
            st, tg, ai_exit = plan.get('stop'), plan.get('target'), ''
            if isinstance(st, (int, float)) and not isinstance(st, bool) and st > 0 and price <= st:
                ai_exit = "at or under the AI's stop %.8g" % st
            elif isinstance(tg, (int, float)) and not isinstance(tg, bool) and tg > 0 and price >= tg:
                ai_exit = "at or over the AI's target %.8g" % tg
            if ai_exit and entry['held'] > DUST:
                entry['exit_reason'] = ai_exit
        ai_done = ai and bool(entry.get('exit_reason'))        # sold at its stop / target: not again
        if entry is None:
            issued = plan.get('issued_price') if plan else None
            if not issued or not issued > 0:
                return ''
            step = self.broker.size_step(product, issued)
            full = planner.round_down(self.settings.hold_plan_dollars / issued, step)
            if full <= 0:
                return ''
            entry = book[pid] = {'product': product, 'full': full, 'held': 0.0, 'bought': 0.0, 'sold': 0.0,
                                 'cost': 0.0, 'proceeds': 0.0, 'fees': 0.0, 'orders': 0,
                                 'opened': self.now.isoformat(timespec='seconds'), 'closed': None}
        active = plan is not None and plan.get('status') in ACTIVE and not ai_done
        target = entry['full'] * float(plan.get('held') or 0.0) if active else 0.0
        delta = target - entry['held']
        if price is None or abs(delta) * price < self.settings.min_order_dollars:
            if not active and entry['held'] <= DUST and not entry['closed']:
                entry['closed'] = self.now.isoformat(timespec='seconds')
            return ''
        side = 'BUY' if delta > 0 else 'SELL'
        if side == 'BUY' and self.kill is not None and self.kill.tripped():
            return ''
        step = self.broker.size_step(product, price)
        size = planner.round_down(abs(delta) if side == 'BUY' else min(abs(delta), entry['held']), step)
        if side == 'SELL' and not active:
            size = entry['held']                       # a closed plan sells everything
        if size <= DUST:
            return ''
        entry['orders'] += 1
        cid = 'oh-%s-%d' % (pid, entry['orders'])
        intent = planner.OrderIntent(product, 'h%d' % entry['orders'], side, 'MARKET', size, cid,
                                     purpose='entry' if side == 'BUY' else 'exit')
        intent = self.broker.normalize(intent)
        try:
            res = self.broker.place(intent.record())
        except BrokerError as error:
            self.ledger.append('refused', plan=pid, product=product, side=side, size=intent.base_size,
                               code=error.code, message=str(error)[:300])
            return '%s %s refused (%s)' % (side, product, error.code or error)
        why = ('the plan holds %.4g of its full size' % float(plan.get('held') or 0.0)) if active else \
            str(entry['exit_reason']) if ai_done else 'the plan is %s' % ((plan or {}).get('status') or 'gone')
        self.ledger.append('placed', plan=pid, intent=intent.record(), order_id=(res or {}).get('order_id'), why=why)
        d = self.broker.order(cid) or {}
        self.ledger.append('status', client_order_id=cid, product=product, **d)
        q, px, fee = float(d.get('filled_qty') or 0.0), d.get('filled_price'), float(d.get('fee') or 0.0)
        if q > 0 and px is not None:
            if side == 'BUY':
                entry['held'] += q
                entry['bought'] += q
                entry['cost'] += q * px
            else:
                entry['held'] = max(0.0, entry['held'] - q)
                entry['sold'] += q
                entry['proceeds'] += q * px
            entry['fees'] += fee
            if not active and entry['held'] <= DUST:
                entry['closed'] = self.now.isoformat(timespec='seconds')
        return '%s %.8g %s' % (side.lower(), q, product)


def run_model(model, data_dir=None, clock=None, bars_loader=None, env=None) -> str:
    """The command line's work (python3 -m oca_trader hold --model M)."""
    from .risk import KillSwitch
    from .settings import TradePaths, TradeSettings
    from .trader import eastern_now
    from oca_cip.config import default_data_dir
    data_dir = Path(data_dir or default_data_dir())
    paths = TradePaths(data_dir)
    settings = TradeSettings.load(paths.settings_file)
    clock = clock or eastern_now
    settings = dataclasses.replace(settings, virtual_cash=settings.hold_virtual_cash)
    broker = VirtualBroker(paths.mode_dir(mode_of(model)) / 'account.json', settings, clock)
    try:                                       # Coinbase's product facts: the size steps and placement rules
        from .cli import load_product_facts
        broker.set_products(load_product_facts())
    except Exception:                          # noqa: BLE001 - without them the default steps
        pass
    t = HoldTrader(model, settings, paths, clock, bars_loader,
                   KillSwitch(paths.kill_file, env if env is not None else os.environ), broker=broker)
    return t.run()
