# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The short side (phase 10): CIP's SHORT WATCH candidates traded as Coinbase futures shorts, on the virtual futures
broker (DEV is virtual only). Rules, kept simple:

  plans      cip_candidates.csv rows with Action SHORT WATCH, Side Short, CIP_Score >= short_min_score, a futures
             contract for the coin (futures.contract_for), and a stop well inside the liquidation (futures.stop_ok).
             Entry: a SELL_STOP at the plan's Entry (the 24 hour low: the breakdown); exit: a BUY_BRACKET at the plan's
             Stop and Target_1. Prices are scaled from spot to the contract by the contract / spot price ratio and
             put on the contract's tick (stops up, targets down, triggers down).
  size       the smaller of short_risk_per_trade / (stop - entry) and what short_max_margin leaves, in whole contracts
  gates      the entry window (entry_start..entry_end ET), short_max_positions, one short per coin per day,
             short_max_daily_loss, the kill switch
  flatten    at flatten_at (23:55 ET) every working order is cancelled and every short bought back (BUY_MARKET)
Ledger: trading/coinbase/virtual_futures/<day>.jsonl (one event per line).

  Candidates: CIP's SHORT WATCH coins are mostly small coins without futures, so `scan` runs the CIP analysis on
  every coin that HAS a Coinbase futures contract and writes screeners/cip/reports/cip_futures_candidates.csv
  (the same columns as cip_candidates.csv); a cycle reads both files.

  python3 -m oca_trader.shorts scan|cycle|flatten|status [--plan FILE]
"""

from __future__ import annotations

import argparse
import datetime
import json
import math
import os
import sys
from pathlib import Path

import pandas as pd

from . import futures as FX
from .settings import TradePaths, TradeSettings
from .virtual import BrokerError
from .virtual_futures import VirtualFuturesBroker


def _f(x):
    try:
        v = float(x)
    except (TypeError, ValueError):
        return None
    return None if v != v else v


def _tick(price, inc, direction):
    if not inc or inc != inc:
        return price
    q = price / inc
    n = math.floor(q + 1e-9) if direction == 'down' else math.ceil(q - 1e-9)
    return round(n * inc, 10)


def plans(candidates: list, futures: list, settings: TradeSettings, spot_prices: dict | None = None,
          now=None) -> tuple:
    """(plans, refused): plans are dicts ready for the broker, refused are (product, why)."""
    out, refused = [], []
    for r in candidates:
        if r.get('Action') != 'SHORT WATCH' or r.get('Side') != 'Short':
            continue
        pid = r.get('Product')
        score = _f(r.get('CIP_Score')) or 0
        if score < settings.short_min_score:
            refused.append((pid, 'CIP score %.0f under %.0f' % (score, settings.short_min_score)))
            continue
        f = FX.contract_for(pid, futures, now)
        if not f:
            refused.append((pid, 'no Coinbase futures contract'))
            continue
        entry, stop, target = _f(r.get('Entry')), _f(r.get('Stop')), _f(r.get('Target_1'))
        spot = (spot_prices or {}).get(pid) or _f(r.get('Close'))
        if None in (entry, stop, target, spot) or not (target < entry < stop):
            refused.append((pid, 'no usable short levels'))
            continue
        ratio = (f.get('price') or spot) / spot
        inc = f.get('price_increment')
        e, s_, t = _tick(entry * ratio, inc, 'down'), _tick(stop * ratio, inc, 'up'), _tick(target * ratio, inc, 'down')
        if not FX.stop_ok(e, s_, f):
            refused.append((pid, 'stop %.4g beyond half the way to liquidation %.4g' % (s_, FX.liquidation(e, f))))
            continue
        per = (s_ - e) * (f.get('contract_size') or 0)
        fee_per = 2 * e * (f.get('contract_size') or 0) * settings.futures_fee_pct / 100
        n_risk = int(settings.short_risk_per_trade // (per + fee_per)) if per > 0 else 0
        n_margin = int(settings.short_max_margin // (FX.margin(1, e, f) or float('inf')))
        n = min(n_risk, n_margin)
        if n < (f.get('base_min_size') or 1):
            refused.append((pid, 'one contract risks more than %.0f or needs more margin' % settings.short_risk_per_trade))
            continue
        out.append({'spot': pid, 'product': f['product_id'], 'contracts': n, 'trigger': e, 'stop': s_, 'target': t,
                    'score': score, 'margin': round(FX.margin(n, e, f), 2), 'liquidation': FX.liquidation(e, f),
                    'perpetual': bool(f.get('perpetual'))})
    out.sort(key=lambda p: -p['score'])
    return out, refused


def scan(futures, out_csv, now=None, provider=None):
    """The CIP analysis of every coin with a futures contract -> out_csv (CIP candidate columns). Returns rows."""
    from oca_cip.config import Settings
    from oca_cip.marketdata import DataError, Provider
    from oca_cip.pipeline import analyze_coin, order_columns
    from oca_cip.storage import atomic_write_csv
    provider = provider or Provider()
    now = pd.Timestamp(now) if now is not None else pd.Timestamp.now(tz='America/New_York')
    settings = Settings()
    snap = {r['product_id']: r for r in provider.snapshot().to_dict(orient='records')}
    roots = sorted({(f.get('root') or '').upper() for f in futures if f.get('root') and not f.get('trading_disabled')})
    rows = []
    for root in roots:
        pid = root + '-USD'
        if pid not in snap:
            continue
        try:
            row, _ = analyze_coin(pid, provider, settings, snap[pid], now)
        except DataError:
            continue
        rows.append({k: v for k, v in row.items() if not k.startswith('_')})
    df = order_columns(pd.DataFrame(rows)) if rows else pd.DataFrame()
    if not df.empty:
        atomic_write_csv(df, out_csv)
    return rows


def _minutes(hhmm):
    h, m = (int(x) for x in hhmm.split(':'))
    return h * 60 + m


class ShortTrader:
    def __init__(self, settings, tpaths: TradePaths, broker: VirtualFuturesBroker, clock, bars_loader):
        self.s, self.tp, self.broker, self.clock, self.bars = settings, tpaths, broker, clock, bars_loader
        self.now = clock()
        self.day = self.now.date()
        self.dir = tpaths.root / 'coinbase' / 'virtual_futures'
        self.ledger_path = self.dir / ('%s.jsonl' % self.day.isoformat())

    def log(self, event, **kw):
        self.dir.mkdir(parents=True, exist_ok=True)
        with open(self.ledger_path, 'a') as f:
            f.write(json.dumps({'time': self.now.isoformat(timespec='seconds'), 'event': event, **kw}) + '\n')

    def records(self):
        if not self.ledger_path.exists():
            return []
        return [json.loads(line) for line in self.ledger_path.read_text().splitlines() if line.strip()]

    def _update(self, products):
        bars = {}
        for p in products:
            try:
                df = self.bars(p)
            except Exception as error:   # noqa: BLE001
                self.log('no_bars', product=p, why=str(error)[:200])
                continue
            if df is not None and len(df):
                bars[p] = df
        self.broker.update(bars)

    def stopped_recently(self):
        """short_cooldown_days (11/30: ZEC shorted and stopped 11/24, 11/25, 11/26): the contracts closed at their
        stop today or on the short_cooldown_days days before (this book's day ledgers)."""
        out = set()
        for k in range(self.s.short_cooldown_days + 1 if self.s.short_cooldown_days > 0 else 0):
            path = self.dir / ('%s.jsonl' % (self.day - datetime.timedelta(days=k)).isoformat())
            if not path.exists():
                continue
            for line in path.read_text().splitlines():
                if '"closed"' not in line:
                    continue
                try:
                    r = json.loads(line)
                except ValueError:
                    continue
                if r.get('event') == 'closed' and r.get('how') == 'stop' and r.get('product'):
                    out.add(r['product'])
        return out

    def day_pnl(self):
        start = next((r['cash'] for r in self.records() if r['event'] == 'start_of_day'), self.broker.state['cash'])
        open_pnl = 0.0
        for p, pos in self.broker.positions().items():
            last = (self.broker.state['last'].get(p) or {}).get('price') or pos['entry']
            size = (self.broker.facts.get(p) or {}).get('contract_size') or 0
            open_pnl += (pos['entry'] - last) * -pos['contracts'] * size
        return self.broker.state['cash'] - start + open_pnl

    def cycle(self, plan_rows, futures):
        if not self.records():
            self.log('start_of_day', cash=self.broker.state['cash'])
        orders = self.broker.state['orders']
        products = {o['product'] for o in orders.values() if o['status'] == 'OPEN'} | set(self.broker.positions())
        self._update(sorted(products))     # sorted: set order changes between processes (PYTHONHASHSEED)
        minute = self.now.hour * 60 + self.now.minute
        if minute >= _minutes(self.s.flatten_at):
            return self.flatten()
        # exits for filled entries
        for cid, o in list(orders.items()):
            if o['kind'] == 'SELL_STOP' and o['status'] == 'FILLED' and not o.get('exit_placed'):
                stop, target = o['stop'], o['target']
                # short_reanchor_exit (11/30): an entry filled away from its trigger (a gap through it) moves the stop
                # and the target by as much, so the bracket keeps the plan's distances (SUP 11/20)
                shift = (o.get('avg') or 0) - o['trigger']
                if self.s.short_reanchor_exit and o.get('avg') and abs(shift) > 1e-12:
                    inc = (self.broker.facts.get(o['product']) or {}).get('price_increment')
                    stop, target = _tick(stop + shift, inc, 'up'), _tick(target + shift, inc, 'down')
                ex = self.broker.place({'client_order_id': cid.replace('-se', '-bx'), 'product': o['product'],
                                        'kind': 'BUY_BRACKET', 'contracts': o['filled'], 'stop': stop,
                                        'target': target})
                o['exit_placed'] = ex['client_order_id']
                self.log('entry_filled', product=o['product'], client_order_id=cid, contracts=o['filled'],
                         price=o['avg'], fee=round(o['fee'], 6))
                self.log('exit_placed', product=o['product'], contracts=o['filled'], stop=stop, target=target)
        for o in orders.values():
            if o['status'] in ('FILLED', 'LIQUIDATED') and o['kind'] in ('BUY_BRACKET', 'LIQUIDATION') \
                    and not o.get('logged'):
                o['logged'] = True
                self.log('closed', product=o['product'], how=o.get('exit') or o['status'].lower(),
                         price=o['avg'], pnl=round(o.get('pnl', 0.0), 2), fee=round(o['fee'], 2))
        self.broker.save()
        notes = []
        if os.path.exists(self.tp.kill_file):
            return 'kill switch: no new shorts'
        if not (_minutes(self.s.entry_start) <= minute < _minutes(self.s.entry_end)):
            return 'outside the entry window; %d shorts open' % len(self.broker.positions())
        if self.day_pnl() <= -self.s.short_max_daily_loss:
            self.log('daily_loss', pnl=round(self.day_pnl(), 2))
            return 'short daily loss reached: no new shorts'
        from oca_common import clock as oclock
        utc_now = self.now.replace(tzinfo=oclock.ET).astimezone(datetime.timezone.utc) if self.now.tzinfo is None \
            else self.now.astimezone(datetime.timezone.utc)
        p_list, refused = plans(plan_rows, futures, self.s, now=utc_now)   # the trader's clock: replays repeat
        done_today = {r['spot'] for r in self.records() if r['event'] == 'entry_placed'}
        working = {o['product'] for o in orders.values() if o['status'] == 'OPEN' and o['kind'] == 'SELL_STOP'}
        for pid, why in refused:
            if pid not in done_today:
                self.log('refused', product=pid, why=why)
        cooling = self.stopped_recently()
        for p in p_list:
            if p['spot'] in done_today or p['product'] in working:
                continue
            if p['product'] in cooling:
                self.log('refused', product=p['spot'],
                         why='stopped out in the last %d day(s): short cooldown' % self.s.short_cooldown_days)
                continue
            if len(self.broker.positions()) + len(working) >= self.s.short_max_positions:
                break
            cid = 'ocaf%s%s-se' % (self.day.strftime('%y%m%d'), p['spot'].split('-')[0])
            try:
                self.broker.place({'client_order_id': cid, 'product': p['product'], 'kind': 'SELL_STOP',
                                   'contracts': p['contracts'], 'trigger': p['trigger'], 'stop': p['stop'],
                                   'target': p['target']})
            except BrokerError as error:
                self.log('rejected', product=p['spot'], code=error.code, why=str(error))
                continue
            working.add(p['product'])
            self.log('entry_placed', **p)
            notes.append('%s %d x %s at %g' % (p['spot'], p['contracts'], p['product'], p['trigger']))
        return ('short entries: ' + ', '.join(notes)) if notes else 'no new shorts; %d open' % len(
            self.broker.positions())

    def flatten(self):
        for cid, o in list(self.broker.state['orders'].items()):
            if o['status'] == 'OPEN':
                self.broker.cancel(cid)
        sold = []
        for p, pos in list(self.broker.positions().items()):
            o = self.broker.place({'client_order_id': 'ocaf%s-flat-%s' % (self.day.strftime('%y%m%d'), p),
                                   'product': p, 'kind': 'BUY_MARKET', 'contracts': -pos['contracts']})
            sold.append('%s %d at %s' % (p, o['filled'], o['avg']))
            self.log('closed', product=p, how='flatten', price=o['avg'], pnl=round(o.get('pnl', 0.0), 2),
                     fee=round(o['fee'], 2))
        self.log('flattened', bought_back=sold)
        return 'flatten: ' + (', '.join(sold) if sold else 'nothing short') + '; day P&L %.2f' % self.day_pnl()


def main(argv=None, bars_loader=None, clock=None, futures_rows=None, candidates=None):
    p = argparse.ArgumentParser(prog='python3 -m oca_trader.shorts')
    p.add_argument('command', choices=['scan', 'cycle', 'flatten', 'status'])
    p.add_argument('--mode', choices=['virtual'], default='virtual')
    p.add_argument('--plan', default=None, help='cip_candidates.csv (default: the CIP reports)')
    args = p.parse_args(argv)
    from oca_common import paths
    from .trader import eastern_now
    root = Path(paths.data_root())
    tp = TradePaths(root)
    rstate = None                   # the regime overlay (trade_settings_<state>.json, 11/24) only on a real run
    if clock is None and bars_loader is None:
        from oca_market import regime as market_regime
        rstate = (market_regime.read() or {}).get('state')
    settings = TradeSettings.load(tp.settings_file, rstate)
    clock = clock or eastern_now
    if futures_rows is None:
        from oca_apis.providers.registry import futures_facts
        futures_rows = futures_facts()
    broker = VirtualFuturesBroker(tp.root / 'coinbase' / 'virtual_futures' / 'account.json', settings, clock,
                                  futures_rows)
    if bars_loader is None:
        from oca_cip.marketdata import Provider, to_ohlcv
        provider = Provider()

        def bars_loader(product):
            return to_ohlcv(provider.market.candles(product, granularity='FIVE_MINUTE', hours=3))
    t = ShortTrader(settings, tp, broker, clock, bars_loader)
    reports = root / 'screeners' / 'cip' / 'reports'
    if args.command == 'scan':
        rows = scan(futures_rows, reports / 'cip_futures_candidates.csv')
        print('%d futures coins analyzed, %d SHORT WATCH' % (len(rows), sum(
            1 for r in rows if r.get('Action') == 'SHORT WATCH')))
        return 0
    if args.command == 'status':
        print(json.dumps({'cash': broker.state['cash'], 'free': broker.free(), 'positions': broker.positions()},
                         indent=1, default=str))
        return 0
    if args.command == 'flatten':
        print(t.flatten())
        return 0
    if candidates is None:
        candidates = []
        for path in ([args.plan] if args.plan else [str(reports / 'cip_futures_candidates.csv'),
                                                     str(reports / 'cip_candidates.csv')]):
            if os.path.exists(path):
                candidates += pd.read_csv(path, float_precision='round_trip').to_dict(orient='records')
        seen, uniq = set(), []
        for r in candidates:                      # the futures scan first: it is the newer analysis of those coins
            if r.get('Product') not in seen:
                seen.add(r.get('Product'))
                uniq.append(r)
        candidates = uniq
    print(t.cycle(candidates, futures_rows))
    return 0


if __name__ == '__main__':
    sys.exit(main())
