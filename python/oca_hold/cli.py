# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The command line of oca_tam_analyzer.py and oca_fam_analyzer.py (one parser, the model's own settings)."""

from __future__ import annotations

import argparse
import logging
import sys
from pathlib import Path

EXIT_OK, EXIT_FAILED, EXIT_PARTIAL, EXIT_BUSY, EXIT_USAGE = 0, 1, 2, 3, 64


def build_parser(prog: str, about: str, settings, version: str) -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(prog=prog, description=about,
                                epilog='Not financial advice. Exit status: 0 done, 2 done but some coins failed (too new listings do not count), '
                                       '1 nothing analyzed, 3 another run is in progress, 64 bad arguments.')
    p.add_argument('products', nargs='*', help='Coins always analyzed, e.g. BTC-USD SOL (USD is assumed)')
    p.add_argument('--top', type=int, default=settings.top, help=f'Coins on the list (default {settings.top})')
    p.add_argument('--min-score', type=float, default=settings.min_score,
                   help=f'Score a coin needs for a plan (default {settings.min_score:g})')
    p.add_argument('--pool', type=int, default=settings.pool,
                   help=f'Coins considered, most traded (TAM) or largest (FAM) first (default {settings.pool})')
    p.add_argument('--min-quote-volume', type=float, default=settings.min_quote_volume,
                   help=f'24 hour dollar volume floor (default {settings.min_quote_volume:,.0f})')
    p.add_argument('--no-watchlists', action='store_true', help='Skip the watch lists of the profiles')
    p.add_argument('--user', help='Only this profile\'s watch lists (default: every profile)')
    p.add_argument('--watchlists-only', action='store_true',
                   help='Only the watch lists (the top 10 page and plan book are left as they are)')
    p.add_argument('--public', action='store_true', help='Ignore any configured Coinbase API key')
    p.add_argument('--keep-runs', type=int, default=settings.keep_runs, help='Archived runs kept')
    p.add_argument('--data-dir', type=Path, help='Data folder (default $OCA_DATA, $OCAdata or ~/oca_data)')
    p.add_argument('--log-level', default='INFO', choices=['DEBUG', 'INFO', 'WARNING', 'ERROR'])
    p.add_argument('--version', action='version', version=version)
    return p


def main(model_cls, settings_cls, prog: str, about: str, version: str, argv=None, provider=None, now=None) -> int:
    from oca_cip.config import FILE_STAMP_FORMAT, default_data_dir, normalize_product
    from oca_cip.logsetup import prune_run_logs, setup_logging
    from oca_cip.storage import run_lock
    d = settings_cls()
    parser = build_parser(prog, about, d, version)
    try:
        args = parser.parse_args(argv)
    except SystemExit as stop:   # argparse exits 2 on bad options; 2 means "some coins failed" here
        return EXIT_USAGE if stop.code else EXIT_OK
    try:
        products = [normalize_product(p) for p in args.products]
        if args.top < 1 or args.pool < 1 or args.keep_runs < 1:
            raise ValueError('--top, --pool and --keep-runs must be 1 or more')
    except ValueError as error:
        parser.print_usage(sys.stderr)
        print(f"error: {error}", file=sys.stderr)
        return EXIT_USAGE
    root = args.data_dir.expanduser() if args.data_dir else default_data_dir()

    import pandas as pd
    from oca_cip.marketdata import MARKET_TZ
    now = pd.Timestamp(now) if now is not None else pd.Timestamp.now(tz=MARKET_TZ)
    now = now.tz_localize(MARKET_TZ) if now.tzinfo is None else now.tz_convert(MARKET_TZ)
    name = f"oca_{model_cls.key}"
    run_log = setup_logging(root / 'logs', now.strftime(FILE_STAMP_FORMAT), args.log_level, name=name)
    log = logging.getLogger(name)
    # the defaults, then $root/etc/oca_<model>.json (read every run: live changes, no restart), then the flags given
    from oca_common import model_settings
    flags = model_settings.given(parser, sys.argv[1:] if argv is None else argv,
                                 ['top', 'min_score', 'pool', 'min_quote_volume', 'keep_runs'])
    settings, _ = model_settings.load(root, name, settings_cls, None, flags, log)
    model = model_cls(settings)
    log.info("%s %s, log %s", model.product, version.split()[-1], run_log)

    from .run import Runner
    try:
        with run_lock(root / 'screeners' / model.key):
            if provider is None:
                from ..marketdata import Provider
                provider = Provider(source='auto', public=args.public)
            runner = Runner(model, root, provider, now)
            if args.watchlists_only:
                result = runner.watchlists_only(args.user)
            else:
                result = runner.run(products, not args.no_watchlists, args.user)
    except BlockingIOError:
        log.error("another %s run is in progress in %s", model.product, root)
        return EXIT_BUSY
    except KeyboardInterrupt:
        log.error("interrupted")
        return EXIT_FAILED
    finally:
        prune_run_logs(root / 'logs', max(settings.keep_runs * 10, 30), name=name)

    if not result.rows:
        log.error("no coin could be analyzed")
        return EXIT_FAILED
    if result.page:
        log.info("page: %s", result.page)
    for wl, page in result.watchlists:
        log.info("watch list %s/%s: %s", wl.user, wl.stem, page)
    return EXIT_PARTIAL if result.errors() else EXIT_OK   # a coin listed too recently is not a failure
