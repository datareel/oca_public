# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
A trader cycle's 5 minute bars when the market data providers are down (oca_prod cpp/oca_trader/bars_fallback.h's
twin). The 12/23 simulator night: with Coinbase (503) and Kraken (520) down together, two trader cycles spent their
whole 240 s slot in download retries and were stopped, so the open position's exits were left to the bracket alone.

    CycleBars(fetch, market_dir, budget_sec, now)   a bars loader: fetch(product) while the cycle's download time is
                                                   under budget_sec (0 = no cap) and no download failed yet; then (and
                                                   for the product whose download failed) the last 3 hours from
                                                   market_follow's cache, var/oca_market/candles/FIVE_MINUTE/<ET day>/
                                                   <product>.jsonl, when its newest bar closed 30 minutes ago or less
    cached(market_dir, product, now)               those cached CANDLE rows, oldest first ([] when none or stale)
"""

from __future__ import annotations

import datetime
import os
import time

from . import early_signals as early

STALE_SEC = 30 * 60


def cached(market_dir, product: str, now: float) -> list:
    if not market_dir:
        return []
    rows = {}
    for o in early.day_lines(os.path.join(market_dir, 'candles', 'FIVE_MINUTE'), product, now):
        t = early.parse_utc(early.fstr(o, 'start'))
        if t and now - 3 * 3600 <= t < now:
            rows[t] = o                            # a bar written again (a later download) wins
    out = [rows[t] for t in sorted(rows)]
    if not out or now - (early.parse_utc(out[-1]['start']) + 300) > STALE_SEC:
        return []
    return out


class CycleBars:
    def __init__(self, fetch, market_dir, budget_sec: int, now: float, to_frame=None, mono=time.monotonic, log=None):
        self.fetch, self.market_dir, self.budget_sec, self.now = fetch, market_dir, budget_sec, now
        self.to_frame, self.mono, self.log = to_frame, mono, log or (lambda m: None)
        self.spent = 0.0
        self.down = ''                              # the first failed download's error: the cache from then on

    def __call__(self, product: str):
        err = self.down
        if not err and self.budget_sec and self.spent >= self.budget_sec:
            err = 'the cycle spent its %d s of downloads' % self.budget_sec
        if not err:
            t0 = self.mono()
            try:
                return self.fetch(product)
            except Exception as e:                  # noqa: BLE001 (every provider failed: no retry this cycle)
                err = self.down = str(e) or e.__class__.__name__
            finally:
                self.spent += self.mono() - t0
        rows = cached(self.market_dir, product, self.now)
        if not rows:
            raise RuntimeError('%s: no fresh bars (%s) and no recent cache' % (product, err))
        last = datetime.datetime.fromtimestamp(early.parse_utc(rows[-1]['start']) + 300, early.ET)
        self.log('%s: no fresh bars (%s), using the cache from %s' % (product, err, last.strftime('%H:%M')))
        return self.to_frame(rows) if self.to_frame else rows
