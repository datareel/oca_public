# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Logging to ~/oca_data/logs and the console."""

from __future__ import annotations

import logging
import logging.handlers
from pathlib import Path

LOGGER_NAME = 'oca_cip'
LOG_FORMAT = '%(asctime)s %(levelname)-7s [%(name)s] %(message)s'
DATE_FORMAT = '%Y-%m-%d %H:%M:%S'


def setup_logging(log_dir: Path, run_stamp: str, console_level: str = 'INFO',
                  max_bytes: int = 10 * 1024 * 1024, backups: int = 10, run_log: bool = True,
                  name: str = LOGGER_NAME) -> Path | None:
    """
    Sends log records to:
      - log_dir/<name>.log         rotating log of every run (10 MB x 10 files by default; name oca_cip,
                                   oca_tam or oca_fam)
      - log_dir/<name>_run_<stamp>.log   the log of this run only
      - the console (stderr)       at console_level
    Returns the path of the run log.
    """
    log_dir.mkdir(parents=True, exist_ok=True)
    formatter = logging.Formatter(LOG_FORMAT, DATE_FORMAT)

    root = logging.getLogger()
    root.setLevel(logging.DEBUG)
    for handler in list(root.handlers):   # a second call (tests) starts clean
        root.removeHandler(handler)
        handler.close()

    rotating = logging.handlers.RotatingFileHandler(log_dir / f'{name}.log', maxBytes=max_bytes,
                                                    backupCount=backups, encoding='utf-8')
    rotating.setLevel(logging.DEBUG)
    rotating.setFormatter(formatter)
    root.addHandler(rotating)

    if run_log:      # (the trader runs every 5 minutes: its wrapper keeps a daily log instead)
        run_log = log_dir / f'{name}_run_{run_stamp}.log'
        run_handler = logging.FileHandler(run_log, encoding='utf-8')
        run_handler.setLevel(logging.DEBUG)
        run_handler.setFormatter(formatter)
        root.addHandler(run_handler)
    else:
        run_log = None

    console = logging.StreamHandler()
    console.setLevel(getattr(logging, console_level.upper(), logging.INFO))
    console.setFormatter(formatter)
    root.addHandler(console)

    # Warnings from pandas / matplotlib go to the log instead of stderr
    logging.captureWarnings(True)
    # Third party libraries only log their own warnings and errors
    for noisy in ('urllib3', 'matplotlib', 'PIL', 'coinbase', 'websocket'):
        logging.getLogger(noisy).setLevel(logging.WARNING)
    return run_log


def prune_run_logs(log_dir: Path, keep: int, name: str = LOGGER_NAME) -> int:
    """Deletes all but the newest `keep` <name>_run_<stamp>.log files. Returns how many were deleted."""
    logs = sorted(log_dir.glob(f'{name}_run_*.log'))
    old = logs[:-keep] if keep > 0 else []
    for path in old:
        try:
            path.unlink()
        except OSError:
            logging.getLogger(LOGGER_NAME).warning("could not delete old log %s", path)
    return len(old)


class TickerAdapter(logging.LoggerAdapter):
    """Prefixes every message with the product id."""

    def process(self, msg, kwargs):
        return f"{self.extra['ticker']}: {msg}", kwargs


def ticker_logger(symbol: str) -> TickerAdapter:
    return TickerAdapter(logging.getLogger(f'{LOGGER_NAME}.ticker'), {'ticker': symbol})
