# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Command line of the CIP run (python3 -m oca_cip)."""

from __future__ import annotations

import argparse
import logging
import sys
from pathlib import Path

from . import __version__
from .config import FILE_STAMP_FORMAT, Paths, Settings, default_data_dir, normalize_product
from .logsetup import prune_run_logs, setup_logging
from .storage import run_lock

EXIT_OK, EXIT_FAILED, EXIT_PARTIAL, EXIT_BUSY, EXIT_USAGE = 0, 1, 2, 3, 64


def build_parser() -> argparse.ArgumentParser:
    d = Settings()
    p = argparse.ArgumentParser(
        prog='python3 -m oca_cip',
        description='OCA CIP: coins in play and the day trade top 10, timed to peak hours (24/7 crypto)')
    p.add_argument('products', nargs='*', help='Coins always analyzed, e.g. BTC-USD SOL (USD is assumed)')
    p.add_argument('--source', default=d.source, choices=['auto', 'coinbase', 'coingecko'],
                   help='Universe source: auto = Coinbase, then CoinGecko (default). Candles always try '
                        'Coinbase, then Kraken')
    p.add_argument('--public', action='store_true', help='Ignore any configured Coinbase API key')
    p.add_argument('--candidates', type=int, default=d.candidates,
                   help=f'Most active screened coins that get the full analysis (default {d.candidates})')
    p.add_argument('--min-quote-volume', type=float, default=d.min_quote_volume,
                   help='24 hour dollar volume floor (default 1000000)')
    p.add_argument('--include-stablecoins', action='store_true', help='Keep USDT, USDC, DAI ... in the screen')
    p.add_argument('--hourly-days', type=int, default=d.hourly_days,
                   help=f'Days of hourly candles per coin (default {d.hourly_days})')
    p.add_argument('--min-score', type=float, default=d.min_score, help='CIP score for LONG / SHORT WATCH')
    p.add_argument('--daytrade-top', type=int, default=d.daytrade_top, help='Coins on the day trade list')
    p.add_argument('--daytrade-min-score', type=float, default=d.daytrade_min_score)
    p.add_argument('--peak-threshold', type=float, default=d.peak_threshold,
                   help='Activity index of a peak hour (default 1.2 = 20%% busier than an average hour)')
    p.add_argument('--no-book', action='store_true', help='Skip the Coinbase order book (spread / depth) checks')
    p.add_argument('--gainers-top', type=int, default=d.gainers_top)
    p.add_argument('--flatten-time', default=d.flatten_time, help='Daily flatten time, US Eastern HH:MM (default 23:55)')
    p.add_argument('--keep-runs', type=int, default=d.keep_runs, help='Archived runs kept')
    v = p.add_argument_group('validation and confidence (instead of a CIP run)')
    v.add_argument('--validate', nargs='?', const='last', metavar='YYYY-MM-DD|last',
                   help="Replay a past trading day's day trade list on its real bars (default: last = yesterday, "
                        "ET), then rebuild the confidence model")
    v.add_argument('--confidence', action='store_true', help='Only rebuild the confidence model')
    v.add_argument('--confidence-lookback', type=int, default=60,
                   help='Trading days of results the confidence model uses (default 60, 0 = all)')
    v.add_argument('--validate-notional', type=float, default=1000.0, help='Dollars per pick (default 1000)')
    v.add_argument('--validate-cutoff', default='00:30',
                   help='Replay the newest list made for the day by this ET time (default 00:30)')
    p.add_argument('--data-dir', type=Path, help='Data folder (default $OCA_DATA, $OCAdata or ~/oca_data)')
    p.add_argument('--log-level', default='INFO', choices=['DEBUG', 'INFO', 'WARNING', 'ERROR'])
    p.add_argument('--version', action='version', version=f'OCA CIP {__version__}')
    return p


# command line dest -> Settings field (the flags a run was given override etc/oca_cip.json)
FLAG_FIELDS = {'source': 'source', 'candidates': 'candidates', 'min_quote_volume': 'min_quote_volume',
               'include_stablecoins': 'include_stablecoins', 'hourly_days': 'hourly_days', 'min_score': 'min_score',
               'daytrade_top': 'daytrade_top', 'daytrade_min_score': 'daytrade_min_score',
               'peak_threshold': 'peak_threshold', 'no_book': 'book', 'gainers_top': 'gainers_top',
               'flatten_time': 'flatten_time', 'keep_runs': 'keep_runs'}


def settings_for_run(parser, args, argv, root, log=None) -> Settings:
    """The run's settings: the defaults, then $root/etc/oca_cip.json (read every run: live changes, no restart;
    oca_common/model_settings.py), then the flags given on the command line."""
    from oca_common import model_settings
    flags = model_settings.given(parser, sys.argv[1:] if argv is None else argv, list(FLAG_FIELDS))
    cli = {FLAG_FIELDS[d]: (not v if d == 'no_book' else v) for d, v in flags.items()}
    settings, _ = model_settings.load(root, 'oca_cip', Settings, model_settings.CIP_KEYS, cli, log)
    return settings


def main(argv=None, provider=None, now=None) -> int:
    parser = build_parser()
    try:
        args = parser.parse_args(argv)
    except SystemExit as stop:   # argparse exits 2 on bad options; 2 means "some coins failed" here
        return EXIT_USAGE if stop.code else EXIT_OK
    try:
        products = [normalize_product(p) for p in args.products]
        if args.candidates < 0 or args.daytrade_top < 1 or args.hourly_days < 10:
            raise ValueError('--candidates cannot be negative, --daytrade-top must be 1 or more, '
                             '--hourly-days 10 or more')
        for name, value in (('--flatten-time', args.flatten_time), ('--validate-cutoff', args.validate_cutoff)):
            hh, mm = (int(x) for x in value.split(':'))
            if not (0 <= hh < 24 and 0 <= mm < 60):
                raise ValueError(f'{name} must be HH:MM')
        if args.validate not in (None, 'last'):
            import datetime
            datetime.date.fromisoformat(args.validate)
        if args.validate_notional <= 0 or args.confidence_lookback < 0:
            raise ValueError('--validate-notional must be positive and --confidence-lookback 0 or more')
    except ValueError as error:
        parser.print_usage(sys.stderr)
        print(f"error: {error}", file=sys.stderr)
        return EXIT_USAGE

    paths = Paths(args.data_dir.expanduser() if args.data_dir else default_data_dir())
    import pandas as pd
    from .marketdata import MARKET_TZ
    now = pd.Timestamp(now) if now is not None else pd.Timestamp.now(tz=MARKET_TZ)
    run_log = setup_logging(paths.logs, now.strftime(FILE_STAMP_FORMAT), args.log_level)
    log = logging.getLogger('oca_cip')
    log.info("OCA CIP %s, log %s", __version__, run_log)
    settings = settings_for_run(parser, args, argv, paths.root, log)

    if args.validate or args.confidence:
        return validate_main(args, settings, paths, provider, now, log)

    from .pipeline import run   # after logging is set up
    try:
        with run_lock(paths.cip):
            if provider is None:
                from .marketdata import Provider
                provider = Provider(source=settings.source, public=args.public)
            result = run(products, settings, paths, provider, now)
    except BlockingIOError:
        log.error("another CIP run is in progress in %s", paths.root)
        return EXIT_BUSY
    except KeyboardInterrupt:
        log.error("interrupted")
        return EXIT_FAILED
    finally:
        prune_run_logs(paths.logs, max(settings.keep_runs * 10, 30))

    if result.results.empty:
        return EXIT_FAILED
    log.info("report: %s", result.report_html)
    log.info("day trade list: %d coins, %s", len(result.daytrade), result.daytrade_watchlist)
    return EXIT_PARTIAL if result.failed else EXIT_OK


def validate_main(args, settings, paths, provider, now, log) -> int:
    """--validate / --confidence: replay a past day (optional), then rebuild the confidence model."""
    import datetime
    from .pipeline import run_confidence, run_validation
    try:
        with run_lock(paths.validation):
            if args.validate:
                day = ((now - datetime.timedelta(days=1)).date() if args.validate == 'last'
                       else datetime.date.fromisoformat(args.validate))
                if provider is None:
                    from .marketdata import Provider
                    provider = Provider(source=settings.source, public=args.public)
                result = run_validation(paths, provider, day, now, args.validate_notional, args.validate_cutoff,
                                        settings.flatten_time)
                if result.list_time is None:
                    run_confidence(paths, now, args.confidence_lookback)
                    return EXIT_FAILED
            run_confidence(paths, now, args.confidence_lookback)
    except BlockingIOError:
        log.error("another validation is in progress in %s", paths.root)
        return EXIT_BUSY
    except KeyboardInterrupt:
        log.error("interrupted")
        return EXIT_FAILED
    return EXIT_PARTIAL if args.validate and result.missing else EXIT_OK
