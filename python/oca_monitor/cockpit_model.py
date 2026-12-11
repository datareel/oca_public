# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
What the OCA cockpit shows, read from the data roots without a window (oca_prod cpp/ocamon/cockpit_model.h
carried over; cockpit_app --dump and the window use the same code). Read only: nothing here writes, places,
cancels or changes anything.

  accounts  every trading/coinbase/<mode>/ folder of production and of each dev core: today's ledger
            (<ET day>.jsonl), account.json, the trader page summary (screeners/cip/trader/cip_trader.json,
            cip_trader_trades.csv, cip_trader_days.csv when its mode is the account's), trading/KILL
  prices    the newest Coinbase products snapshot (var/oca_market/products/<UTC day>.jsonl)
  health    proc/oca_process_check.json, each manager's var/<name>/heartbeat and state.json, the regime
            (var/oca_market/regime.json), the settings problems (var/oca_settings_problems.json)
"""

from __future__ import annotations

import datetime
import os
import time

from .common import NAN, dump, fnum, isnan, jstr, mtime_of, num, parse_line, read_csv, read_json, read_text


class Position:
    def __init__(self, product, q):
        self.product, self.qty, self.price, self.avg_buy = product, q, NAN, NAN

    def value(self):
        return NAN if isnan(self.price) else self.qty * self.price

    def pnl(self):
        return NAN if isnan(self.price) or isnan(self.avg_buy) else self.qty * (self.price - self.avg_buy)


class Order:
    pass


class Event:
    def __init__(self, t, ev, product, text=''):
        self.time, self.event, self.product, self.text = t, ev, product, text


class Account:
    def __init__(self, root_name, root, mode, production):
        self.root_name, self.root, self.mode, self.production = root_name, root, mode, production
        self.dir = root + '/trading/coinbase/' + mode
        self.has_account = self.has_summary = False
        self.cash = self.start_cash = NAN
        self.positions, self.working, self.events = [], [], []
        self.refusals, self.refused_products = {}, {}
        self.placed = self.fills = self.cancels = self.previews = self.errors = self.cycles = 0
        self.last_cycle = self.kill = ''
        self.ledger_age = self.cycle_age = -1
        self.goal = None
        self.summary = None
        self.trades, self.days = [], []
        self.today_net = self.to_date_net = NAN
        self.today_trades = self.today_wins = self.wins = self.losses = 0

    def live(self):
        return self.mode == 'live'

    def preview(self):
        return self.mode == 'live_preview'

    def label(self):
        m = {'live': 'LIVE', 'live_preview': 'live preview', 'virtual_futures': 'virtual futures (shorts)'}.get(
            self.mode, self.mode)
        return ('production ' if self.production else 'dev core ' + self.root_name + ' ') + m

    def open_value(self):
        return sum(p.value() for p in self.positions if not isnan(p.value()))

    def open_pnl(self):
        return sum(p.pnl() for p in self.positions if not isnan(p.pnl()))


class Manager:
    pass


class Snapshot:
    def __init__(self):
        self.now = 0
        self.et_day = self.et_clock = self.prices_time = ''
        self.accounts, self.managers = [], []
        self.prices = {}
        self.check = self.regime = self.settings_problems = None
        self.check_age = self.cip_age = self.prices_age = -1


def load_prices(main_root, now, s):
    for back in range(2):
        if s.prices:
            break
        day = datetime.datetime.fromtimestamp(now - back * 86400, datetime.timezone.utc).strftime('%Y-%m-%d')
        p = main_root + '/var/oca_market/products/' + day + '.jsonl'
        try:
            with open(p, 'rb') as f:
                f.seek(0, 2)
                size = f.tell()
                take = min(size, 4 * 1024 * 1024)
                f.seek(size - take)
                buf = f.read(take).decode('utf-8', 'replace')
        except OSError:
            continue
        parts = buf.split('\n')
        lines = [ln for ln in parts[1:] if ln]       # the first piece may be cut
        if parts and parts[-1] == '':
            pass
        newest = ''
        for line in reversed(lines):
            try:
                j = parse_line(line)
            except ValueError:
                continue
            ts = jstr(j, 'timestamp_utc')
            if not newest:
                newest = ts
            if ts != newest and len(s.prices) > 50:
                break
            pid = jstr(j, 'product_id')
            pr = j.get('price') if isinstance(j, dict) else None
            if pid and isinstance(pr, (int, float)) and not isinstance(pr, bool) and pid not in s.prices:
                s.prices[pid] = float(pr)
        s.prices_time = newest
        m = mtime_of(p)
        s.prices_age = -1 if m < 0 else now - m


def _ledger_lines(path):
    try:
        with open(path, encoding='utf-8', errors='replace') as f:
            return f.read().split('\n')
    except OSError:
        return []


def load_account(a, s):
    acct = read_json(a.dir + '/account.json')
    if isinstance(acct, dict):
        a.has_account = True
        a.cash = num(acct, 'cash', NAN)
        a.start_cash = num(acct, 'start_cash', NAN)
        cost, qty_b = {}, {}
        orders = acct.get('orders')
        if isinstance(orders, dict):
            for cid in sorted(orders):
                o = orders[cid]
                r = Order()
                r.client_id = cid
                r.product, r.side, r.leg = jstr(o, 'product'), jstr(o, 'side'), jstr(o, 'leg')
                r.purpose, r.type, r.status = jstr(o, 'purpose'), jstr(o, 'order_type'), jstr(o, 'status')
                r.placed_at, r.why_not = jstr(o, 'placed_at'), jstr(o, 'why_not')
                r.size, r.limit = num(o, 'base_size'), num(o, 'limit_price', NAN)
                r.stop, r.filled = num(o, 'stop_price', NAN), num(o, 'filled_qty')
                if r.status in ('OPEN', 'PENDING', 'QUEUED'):
                    a.working.append(r)
                fp = o.get('filled_price') if isinstance(o, dict) else None
                if r.side == 'BUY' and r.filled > 0 and isinstance(fp, (int, float)) and not isinstance(fp, bool):
                    cost[r.product] = cost.get(r.product, 0.0) + r.filled * fp
                    qty_b[r.product] = qty_b.get(r.product, 0.0) + r.filled
        pos = acct.get('positions')
        if isinstance(pos, dict):
            for k in sorted(pos):
                v = pos[k]
                q = float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else num(v, 'qty')
                if q <= 0:
                    continue
                p = Position(k, q)
                if k in s.prices:
                    p.price = s.prices[k]
                if qty_b.get(k, 0) > 0:
                    p.avg_buy = cost[k] / qty_b[k]
                a.positions.append(p)
        a.positions.sort(key=lambda p: p.product)
    ledger = a.dir + '/' + s.et_day + '.jsonl'
    mt = mtime_of(ledger)
    a.ledger_age = -1 if mt < 0 else s.now - mt
    for stamp in ('trader_cycle' if a.mode == 'virtual' else 'trader_cycle_' + a.mode,
                  'shorts_cycle' if a.mode == 'virtual_futures' else ''):
        if not stamp:
            continue
        st = mtime_of(a.root + '/proc/' + stamp + '.last')
        if st >= 0 and (a.cycle_age < 0 or s.now - st < a.cycle_age):
            a.cycle_age = s.now - st
    for line in _ledger_lines(ledger):
        try:
            e = parse_line(line)
        except ValueError:
            continue
        if not isinstance(e, dict):
            continue
        ev, t = jstr(e, 'event'), jstr(e, 'time')
        if ev == 'cycle_ok':
            a.cycles += 1
            a.last_cycle = t
            continue
        if ev == 'goal':
            a.goal = e
            continue
        r = Event(t[11:19] if len(t) >= 19 else t, ev, jstr(e, 'product'))
        if ev == 'refused':
            why = jstr(e, 'reason')
            a.refusals[why] = a.refusals.get(why, 0) + 1
            a.refused_products.setdefault(why, set()).add(r.product)
            r.text = why
        elif ev in ('placed', 'previewed'):
            i2 = e['intent'] if 'intent' in e else e
            r.product = jstr(i2, 'product')
            purpose = jstr(i2, 'purpose')
            r.text = ('%s %s %s %g @ %s%s' % (jstr(i2, 'side'), jstr(i2, 'order_type'), jstr(i2, 'leg'),
                                             num(i2, 'base_size'), jstr(i2, 'limit_price'),
                                             '' if not purpose else ' (' + purpose + ')'))[:199]
            if ev == 'placed':
                a.placed += 1
            else:
                a.previews += 1
        elif ev == 'status':
            st = jstr(e, 'status')
            r.text = st + (' filled ' + jstr(e, 'filled_qty') + ' @ ' + jstr(e, 'filled_price')
                           if num(e, 'filled_qty') > 0 else '')
            if st == 'FILLED':
                a.fills += 1
            if st == 'OPEN':
                continue
        elif ev == 'cancel_requested':
            a.cancels += 1
            r.text = jstr(e, 'client_order_id') + ' ' + jstr(e, 'reason')
        elif ev in ('error', 'broker_error', 'rejected'):
            a.errors += 1
            r.text = _cut(dump(e), 240)
        else:
            rest = {k: v for k, v in e.items() if k not in ('time', 'event', 'product')}
            r.text = _cut(dump(rest), 240)
        a.events.append(r)
    a.kill = read_text(a.root + '/trading/KILL').rstrip()
    sm = read_json(a.root + '/screeners/cip/trader/cip_trader.json')
    if isinstance(sm, dict) and jstr(sm, 'mode') == a.mode:
        a.has_summary = True
        a.summary = sm
        a.trades = read_csv(a.root + '/screeners/cip/trader/cip_trader_trades.csv')
        a.days = read_csv(a.root + '/screeners/cip/trader/cip_trader_days.csv')
        a.to_date_net = num(sm, 'net', NAN)
        a.today_net = 0.0
        for d in a.days:
            if d.get('Day', '') == s.et_day:
                a.today_net = fnum(d.get('Net', ''))
                a.today_trades = int(fnum(d.get('Trades', '')))
                a.today_wins = int(fnum(d.get('Wins', '')))
        for t in a.trades:
            if t.get('Result', '') == 'Win':
                a.wins += 1
            elif t.get('Result', '') == 'Loss':
                a.losses += 1


def _cut(text: str, n: int) -> str:
    """std::string::substr(0, n) of UTF-8 text: n bytes (a cut character shows as the C++ bytes do)."""
    b = text.encode('utf-8')
    return text if len(b) <= n else b[:n].decode('utf-8', 'replace')


def load_managers(root, prefix, s):
    dirs = []

    def walk(d, depth):
        if os.path.exists(d + '/heartbeat'):
            dirs.append(d)
        if depth >= 2:
            return
        try:
            names = os.listdir(d)
        except OSError:
            return
        for n in names:
            if n != 'control' and os.path.isdir(d + '/' + n):
                walk(d + '/' + n, depth + 1)
    try:
        for n in os.listdir(root + '/var'):
            if os.path.isdir(root + '/var/' + n) and '_manager' in n:
                walk(root + '/var/' + n, 0)
    except OSError:
        pass
    for d in sorted(dirs):
        m = Manager()
        m.name = prefix + d[len(root) + 5:]
        hb = mtime_of(d + '/heartbeat')
        m.heartbeat_age = -1 if hb < 0 else s.now - hb
        st = read_json(d + '/state.json')
        m.paused = isinstance(st, dict) and st.get('paused', False) is True
        m.why = jstr(st, 'reason')
        m.last_job, m.last_rc = '', 0
        if isinstance(st, dict) and isinstance(st.get('last_run'), dict):
            m.last_job = jstr(st['last_run'], 'job')
            m.last_rc = int(num(st['last_run'], 'rc'))
        m.stopped = os.path.exists(d + '/stopped')
        m.state = ('stopped' if m.stopped else 'paused' if m.paused else 'never ran' if m.heartbeat_age < 0
                   else 'NOT RUNNING' if m.heartbeat_age > 600 else 'slow' if m.heartbeat_age > 180 else 'running')
        s.managers.append(m)


class Root:
    def __init__(self, name, root, production=False):
        self.name, self.root, self.production = name, root, production


def _rank(m):
    return {'live': 0, 'live_preview': 1, 'paper': 2, 'virtual': 3}.get(m, 4)


def load(roots, now=0):
    from .common import et_of
    s = Snapshot()
    s.now = now or int(time.time())
    et = et_of(s.now)
    s.et_day = et.strftime('%Y-%m-%d')
    s.et_clock = '%02d:%02d:%02d ET' % (et.hour, et.minute, et.second)
    main = roots[0].root if roots else ''
    load_prices(main, s.now, s)
    for r in roots:
        try:
            modes = [n for n in os.listdir(r.root + '/trading/coinbase') if os.path.isdir(r.root + '/trading/coinbase/' + n)]
        except OSError:
            modes = []
        modes.sort(key=lambda m: (_rank(m), m))
        for m in modes:
            a = Account(r.name, r.root, m, r.production)
            load_account(a, s)
            s.accounts.append(a)
        load_managers(r.root, '' if r.production else r.name + ': ', s)
    s.check = read_json(main + '/proc/oca_process_check.json')
    c = mtime_of(main + '/proc/oca_process_check.json')
    s.check_age = -1 if c < 0 else s.now - c
    cip = mtime_of(main + '/screeners/cip/reports/cip_daytrade_top10.csv')
    s.cip_age = -1 if cip < 0 else s.now - cip
    s.regime = read_json(main + '/var/oca_market/regime.json')
    s.settings_problems = read_json(main + '/var/oca_settings_problems.json')
    return s


def verdict(s):
    live = None
    for a in s.accounts:
        if a.production and a.live():
            live = a
    if live is None or (not live.fills and not live.has_summary):
        return 'LIVE: NOT TRADING LIVE YET (live preview checks orders, places none)'
    return 'LIVE: today %+.2f, to date %+.2f' % (0.0 if isnan(live.today_net) else live.today_net,
                                                 0.0 if isnan(live.to_date_net) else live.to_date_net)
