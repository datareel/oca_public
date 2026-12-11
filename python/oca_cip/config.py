# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Settings and the ~/oca_data directory layout of OCA CIP."""

from __future__ import annotations

import re
from dataclasses import dataclass, field
from pathlib import Path

TIMESTAMP_FORMAT = '%Y-%m-%d %H:%M:%S'
FILE_STAMP_FORMAT = '%Y%m%d_%H%M%S'
CSS_DIR_NAME = 'css'

# Coinbase product ids accepted on the command line: BTC-USD, ETH-USDC, 1INCH-USD ...
PRODUCT_PATTERN = re.compile(r'^[A-Z0-9]{1,20}-[A-Z]{2,6}$')

def import_market_data():
    """The market data layer as the CIP code uses it (oca_cip.market: oca_apis + oca_market, same names as
    open_crypto's oca_market module)."""
    from . import market
    return market


def default_data_dir() -> Path:
    """The OCA data root (oca_common.paths: $OCA_DATA, $OCAdata, else ~/oca_data)."""
    from oca_common import paths
    return Path(paths.data_root())


def normalize_product(text: str, quote: str = 'USD') -> str:
    """'btc' -> 'BTC-USD', 'eth-usdc' -> 'ETH-USDC'. Raises ValueError for anything else."""
    symbol = text.strip().upper()
    if '-' not in symbol:
        symbol = f'{symbol}-{quote}'
    if not PRODUCT_PATTERN.match(symbol):
        raise ValueError(f"invalid product id: {text!r}")
    return symbol


@dataclass
class Paths:
    """Every directory OCA CIP reads or writes."""
    root: Path

    @property
    def logs(self) -> Path:
        return self.root / 'logs'

    @property
    def cip(self) -> Path:
        return self.root / 'screeners' / 'cip'

    @property
    def reports(self) -> Path:
        return self.cip / 'reports'

    @property
    def archive(self) -> Path:
        return self.reports / 'archive'

    @property
    def watchlists(self) -> Path:
        return self.cip / 'watchlists'

    @property
    def css(self) -> Path:
        return self.cip / CSS_DIR_NAME

    @property
    def validation(self) -> Path:
        """Validation backtests, the learning database and the confidence model (phase 4)."""
        return self.cip / 'validation'

    @property
    def market_data(self) -> Path:
        """Shared with python/get_market_data (snapshots, peak-hour profiles)."""
        return self.root / 'proc' / 'crypto_market_data'

    @property
    def peak_hours(self) -> Path:
        return self.market_data / 'peak_hours'

    @property
    def all_crypto(self) -> Path:
        """OCA TAM reports (phase 5): a coin links to its TAM report when there is one."""
        return self.root / 'all_crypto'

    def create(self) -> None:
        for path in (self.logs, self.reports, self.archive, self.watchlists / 'archive', self.css,
                     self.validation / 'archive', self.market_data, self.peak_hours):
            path.mkdir(parents=True, exist_ok=True)


@dataclass
class Settings:
    """Screen and scoring settings. The defaults match the command line defaults."""
    # Candidate list (from the snapshot of every Coinbase coin)
    source: str = 'auto'                 # auto (Coinbase, then CoinGecko) | coinbase | coingecko
    quotes: tuple = ('USD',)
    min_quote_volume: float = 1_000_000  # 24h dollar volume floor: thinner books are not day-tradable
    min_price: float = 0.0               # crypto has no "penny stock" floor; liquidity is the filter
    include_stablecoins: bool = False
    candidates: int = 40                 # best pre-screened coins that get the full analysis
    always: tuple = ('BTC-USD', 'ETH-USD')   # always analyzed: they set the market regime
    # Analysis
    hourly_days: int = 30                # hourly candles per coin (720 bars): signals and peak hours
    min_bars: int = 200                  # hourly bars needed to analyze a coin
    fresh_bars: int = 6                  # a SAR flip or MACD cross this recent (hours) is fresh
    breakout_hours: int = 168            # breakout = beyond the prior 7 day high / low
    min_score: float = 50.0              # CIP score for LONG WATCH / SHORT WATCH
    # Day trade top list
    daytrade_top: int = 10
    daytrade_min_score: float = 30.0
    daytrade_lookback: int = 30          # days of run-ups and dips the levels come from
    peak_threshold: float = 1.2          # activity index of a peak hour (peak_hours.DEFAULT_THRESHOLD)
    peak_soon_hours: int = 2             # a window starting this soon counts as "starting now"
    max_spread_pct: float = 0.5          # wider than this gets a liquidity warning
    min_depth_usd: float = 50_000        # dollars within 2% of mid on each side
    book: bool = True                    # fetch the Coinbase order book of each day trade candidate
    # Gainers lists
    gainers_top: int = 25
    gainers_min_change: float = 0.02
    # Trading day (the trader's flatten time): plans are for the ET calendar day until this time
    flatten_time: str = '23:55'
    weekend_size: float = 0.5            # the trader trades weekends at this fraction of normal size
    # Production
    keep_runs: int = 60
    site_url: str = 'https://ocacore.com/crypto/cip'
    extra: dict = field(default_factory=dict)
