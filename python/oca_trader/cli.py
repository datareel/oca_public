# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Command line of the OCA trader (python3 -m oca_trader). DEV modes: off and virtual (settings.check_mode)."""

from __future__ import annotations

import argparse
import dataclasses
import fcntl
import json
import logging
import os
import shutil
import time
from pathlib import Path

from oca_cip import logsetup
from oca_cip.config import FILE_STAMP_FORMAT, TIMESTAMP_FORMAT, default_data_dir
from . import report
from .virtual import BrokerError, VirtualBroker
from .risk import KillSwitch
from .settings import MODES, TradeConfigError, TradePaths, TradeSettings, check_mode
from .trader import Trader, eastern_now

log = logging.getLogger('oca_trader')

COMMANDS = ('check', 'cycle', 'flatten', 'status', 'goal', 'report', 'kill', 'unkill', 'reset-virtual', 'manual',
            'manual-status', 'hold', 'settings-check')


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog='python3 -m oca_trader',
                                description='OCA CIP trader, DEV: the virtual broker only (paper and live run in '
                                            'production, oca_prod)')
    p.add_argument('command', choices=COMMANDS)
    p.add_argument('--mode', choices=MODES, default='off',
                   help='off (default: do nothing) or virtual (the realistic fill model on Coinbase bars)')
    p.add_argument('--data-dir', type=lambda s: Path(s).expanduser(), default=None,
                   help='OCA data directory (default: $OCA_DATA or ~/oca_data)')
    p.add_argument('--plan-file', type=lambda s: Path(s).expanduser(), default=None,
                   help='day trade plan CSV (default: <data-dir>/screeners/cip/reports/cip_daytrade_top10.csv)')
    p.add_argument('--settings-file', type=lambda s: Path(s).expanduser(), default=None,
                   help='trade limits JSON (default: <data-dir>/trading/trade_settings.json)')
    p.add_argument('--reason', default='manual', help='kill: the reason recorded with the kill switch')
    p.add_argument('--cash', type=float, default=None,
                   help='reset-virtual: the new virtual account cash (default: virtual_cash in trade_settings.json)')
    p.add_argument('--flatten', action='store_true', help='kill: also market-sell everything the trader holds')
    p.add_argument('--model', choices=['tam', 'fam'], help='hold: the TAM or FAM plans to follow (hold_trader.py)')
    p.add_argument('--log-level', default='INFO', choices=['DEBUG', 'INFO', 'WARNING', 'ERROR'])
    return p


def coinbase_bars_loader(settings=None, env=None):
    """The last 3 hours of 5 minute bars from the OCA market data layer (Coinbase, Kraken backup); with settings,
    capped at bars_net_budget_sec of downloads a cycle and market_follow's cache after that or after a failed
    download (bars_fallback.py)."""
    from oca_cip.marketdata import Provider, to_ohlcv
    provider = Provider()

    def load(product):
        return to_ohlcv(provider.market.candles(product, granularity='FIVE_MINUTE', hours=3))
    if settings is None:
        return load
    import pandas as pd
    from oca_market import regime as market_regime
    from . import bars_fallback
    return bars_fallback.CycleBars(load, market_regime.folder(env, read=True), settings.bars_net_budget_sec,
                                   time.time(), to_frame=lambda rows: to_ohlcv(pd.DataFrame(rows)), log=log.warning)


def make_broker(mode: str, tpaths: TradePaths, settings: TradeSettings, clock, env=None, products=True):
    """The virtual broker (the only one in DEV), with Coinbase's product facts for its placement rules."""
    if mode != 'virtual':
        raise TradeConfigError(f"no broker for mode {mode!r} in DEV (virtual only)")
    broker = VirtualBroker(tpaths.account_file(mode), settings, clock)
    if products:
        try:
            broker.set_products(load_product_facts())
        except Exception as error:     # noqa: BLE001 - without facts the broker uses its default steps
            log.warning("no Coinbase product facts (%s): default size steps, no product rules", error)
    return broker


def load_product_facts():
    """Coinbase's PRODUCT rows (status flags, increments, 24 h volume) for the virtual broker's placement rules."""
    from oca_apis.providers import registry
    return registry.MarketData().products('USD', order=['coinbase'])


def reset_virtual(tpaths: TradePaths, mode: str, settings: TradeSettings, cash: float, clock) -> str:
    """Archive the simulated account, its ledgers and the trader page into <mode dir>/archive_<stamp>/ (nothing is
    deleted), with final.json (cash, coins valued at their last price, equity, trades, net), then start a new account
    with `cash` and no coins. The virtual account only."""
    if mode != 'virtual':
        raise TradeConfigError(f"reset-virtual works on the virtual account only, not {mode!r}")
    if not cash or cash <= 0:
        raise TradeConfigError('reset-virtual needs --cash above 0')
    now = clock()
    mode_dir, account = tpaths.mode_dir(mode), tpaths.account_file(mode)
    archive = mode_dir / f"archive_{now:%Y%m%d_%H%M%S}"
    final = {'archived_at': now.isoformat(timespec='seconds'), 'archive': archive.name}
    if account.exists():
        old = VirtualBroker(account, settings, clock)
        held = {p: {'qty': q, 'last_price': old.last_price(p), 'value': round(q * (old.last_price(p) or 0), 2)}
                for p, q in old.positions().items()}
        trades, days = report.collect(mode_dir, now.date(), {p: h['last_price'] for p, h in held.items()})
        closed = [t for t in trades if t['Result'] != 'Open']
        final.update(start_cash=old.state.get('start_cash'), created=old.state.get('created'),
                     cash=old.total_cash(), positions=held,
                     equity=round(old.total_cash() + sum(h['value'] for h in held.values()), 2),
                     open_orders=len(old._open()), days=len(days), first_day=days[0]['Day'] if days else None,
                     last_day=days[-1]['Day'] if days else None, trades=len(trades), closed=len(closed),
                     wins=sum(1 for t in closed if t['Result'] == 'Win'),
                     net=round(sum(d['Net'] for d in days), 2), fees=round(sum(d['Fees'] for d in days), 2))
    archive.mkdir(parents=True)
    for path in [account] + sorted(mode_dir.glob('*.jsonl')):
        if path.exists():
            shutil.move(str(path), archive / path.name)
    if tpaths.report_dir.exists():
        shutil.copytree(tpaths.report_dir, archive / 'report')
    (archive / 'final.json').write_text(json.dumps(final, indent=1, default=str) + '\n')
    new = VirtualBroker(account, dataclasses.replace(settings, virtual_cash=cash), clock)
    new.state['previous'] = {k: final.get(k) for k in ('archive', 'start_cash', 'equity', 'trades', 'net',
                                                        'first_day', 'last_day')}
    new.save()
    return (f"{mode} account reset to {cash:.2f}; the old one (equity {final.get('equity')}, "
            f"{final.get('trades')} trades, net {final.get('net')}) is in {archive}")


def write_report(trader: Trader, tpaths: TradePaths) -> str:
    status = trader.status()
    status['previous'] = trader.broker.state.get('previous') if hasattr(trader.broker, 'state') else None
    prices = {p: trader.broker.last_price(p) for p in status['held']}
    status['start_cash'] = trader.broker.state.get('start_cash') if hasattr(trader.broker, 'state') else \
        report.first_cash(tpaths.mode_dir(trader.mode))
    head = report.write(tpaths.report_dir, trader.mode, tpaths.mode_dir(trader.mode), trader.day, status, prices,
                        trader.now.strftime(TIMESTAMP_FORMAT) + ' ET')
    return (f"trader page written to {tpaths.report_dir}: {head['trades']} trades over {head['days']} day(s), "
            f"net {head['net']:.2f}, fees {head['fees']:.2f}")


def main(argv=None, broker=None, bars_loader=None, clock=None, env=None) -> int:
    args = build_parser().parse_args(argv)
    env = os.environ if env is None else env
    data_dir = args.data_dir or default_data_dir()
    tpaths = TradePaths(data_dir)
    clock = clock or eastern_now
    now = clock()
    logsetup.setup_logging(data_dir / 'logs', 'trader_' + now.strftime(FILE_STAMP_FORMAT),
                           console_level=args.log_level, run_log=False)

    if args.command == 'settings-check':        # 11/27 (oca_prod c402dfa; oca_cores.agent trader_refuses): the file loads
        try:                                    # as trade settings, else why not
            TradeSettings.load(args.settings_file or tpaths.settings_file)
        except Exception as error:   # noqa: BLE001 - any load failure is a refusal
            print(error)
            return 1
        print('ok')
        return 0
    if args.command == 'hold':                  # the TAM / FAM hold trader: its own virtual account per model
        if not args.model:
            print('ERROR: hold needs --model tam|fam')
            return 2
        from .hold_trader import mode_of, run_model
        tpaths.create(mode_of(args.model))
        with open(tpaths.lock_file(mode_of(args.model)), 'w') as lock:
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                print('another hold run holds the lock: exiting')
                return 0
            print(run_model(args.model, data_dir, clock, bars_loader if bars_loader is not None else coinbase_bars_loader(), env))
        return 0
    if args.command == 'unkill':
        reason = KillSwitch(tpaths.kill_file, env).clear()
        print(f"kill switch cleared (was: {reason or 'not tripped'})")
        return 0
    if args.command == 'kill' and args.mode == 'off':     # no broker: just block every mode
        KillSwitch(tpaths.kill_file, env).trip(args.reason, now)
        print(f"kill switch tripped: {args.reason} (no orders cancelled: give --mode to cancel them)")
        return 0
    if args.mode == 'off':
        print('mode is off: nothing to do (use --mode virtual)')
        return 0
    try:
        if args.command not in ('kill', 'status', 'report', 'goal', 'manual-status') or args.mode != 'virtual':
            check_mode(args.mode, env)      # (kill / status / report / goal work while trading is disabled; DEV: virtual only)
        rstate = None                   # the regime overlay (trade_settings_<state>.json) only on a real run
        if clock is None and bars_loader is None and args.mode not in ('live', 'live_preview'):
            from oca_market import regime as market_regime
            rstate = (market_regime.read(env) or {}).get('state')
        settings = TradeSettings.load(args.settings_file or tpaths.settings_file, rstate).for_mode(args.mode)
        tpaths.create(args.mode)
        with open(tpaths.lock_file(args.mode), 'w') as lock:
            try:
                fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            except BlockingIOError:
                print('another trader run holds the lock: exiting')
                return 0
            if args.command == 'reset-virtual':
                print(reset_virtual(tpaths, args.mode, settings, args.cash or settings.virtual_cash, clock))
                return 0
            broker = broker or make_broker(args.mode, tpaths, settings, clock, env)
            trader = Trader(args.mode, settings, tpaths, broker, args.plan_file or tpaths.plan_file(),
                            bars_loader=bars_loader if bars_loader is not None else
                            (coinbase_bars_loader(settings, env) if args.command in ('cycle', 'flatten', 'kill', 'manual')
                             else None),
                            clock=clock, kill=KillSwitch(tpaths.kill_file, env))
            if clock is None and bars_loader is None:     # a real run (not a test or replay): entry_gates regime
                from oca_market import regime as market_regime
                trader.regime_file = os.path.join(market_regime.folder(env, read=True), 'regime.json')
                from oca_news import store as news_store
                trader.news_file = os.path.join(news_store.folder(env), 'breaking.json')
                trader.agent_reads = args.mode == 'virtual'       # oca_cores.agent decisions (only an agent core has them)
                try:                                    # an ai_trader core (agent.own_trades): its agent's trade plan only
                    from oca_cores import agent as core_agent, registry as core_registry
                    trader.agent_cfg = core_agent.agent_config(core_registry.resolve(None, env)[2])
                except Exception:   # noqa: BLE001 - no registry or manifest: a plain core
                    trader.agent_cfg = None
            if args.command == 'check':
                print(f"{args.mode}: {broker.account_id()}, cash {broker.cash():.2f}, "
                      f"{len(broker.positions())} positions, kill switch {trader.kill.reason() or 'clear'}")
            elif args.command == 'cycle':
                print(trader.cycle())
            elif args.command == 'flatten':
                print(trader.flatten())
            elif args.command == 'manual':            # the manual tickets now (the window runs it after a ticket)
                print(trader.work_manual())
            elif args.command == 'manual-status':
                print(trader.manual.write_status().read_text(), end='')
            elif args.command == 'goal':
                print(trader.goal_projection())
            elif args.command == 'status':
                print(json.dumps(trader.status(), indent=2, default=str))
            elif args.command == 'report':
                print(write_report(trader, tpaths))
            elif args.command == 'kill':
                print(trader.trip(args.reason, flatten=args.flatten))
    except TradeConfigError as error:
        log.error("%s", error)
        print(f"ERROR: {error}")
        return 2
    except BrokerError as error:
        log.error("Broker error: %s", error)
        print(f"BROKER ERROR: {error}")
        return 1
    return 0
