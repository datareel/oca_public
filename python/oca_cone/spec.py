# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The cone's specification: horizons, quantiles, the baseline and the model's evaluation. oca_prod's C++ cone
evaluates forecast_model.json with the same steps in the same order.

Times: an origin is a CIP list's run time (US Eastern); bars are Coinbase hourly bars (UTC starts); the origin price
is the close of the last bar that ENDED at or before the origin, so a forecast never sees an open bar.
"""

from __future__ import annotations

import math

HORIZONS = ('1h', '4h', '12h', 'flat')        # CIP's: 'flat' = to the 23:55 ET flatten of the plan day
HOURS = {'1h': 1, '4h': 4, '12h': 12}
# The cone of each model (owner 11/18: "the forecast cone for each model"). CIP on hourly bars; TAM and FAM on Coinbase
# daily bars (UTC days): sigma per bar, the horizon in hours, the baseline z x sigma x sqrt(hours / bar_hours).
MODELS = {
    'cip': {'horizons': HORIZONS, 'hours': HOURS, 'bar_hours': 1, 'rv_bars': 24, 'granularity': 'ONE_HOUR'},
    'tam': {'horizons': ('1d', '3d', '7d', '14d'), 'hours': {'1d': 24, '3d': 72, '7d': 168, '14d': 336},
            'bar_hours': 24, 'rv_bars': 30, 'granularity': 'ONE_DAY'},
    'fam': {'horizons': ('7d', '30d', '90d'), 'hours': {'7d': 168, '30d': 720, '90d': 2160},
            'bar_hours': 24, 'rv_bars': 90, 'granularity': 'ONE_DAY'},
}
TAUS = (0.10, 0.25, 0.50, 0.75, 0.90)
TAU_KEYS = ('q10', 'q25', 'q50', 'q75', 'q90')
NORMAL_Z = (-1.2815515655446004, -0.6744897501960817, 0.0, 0.6744897501960817, 1.2815515655446004)
RV_BARS = 24                  # realized volatility over the last 24 hourly returns
SIGMA_DEFAULT = 0.01          # per hour when nothing is known
SIGMA_FLOOR = 0.001
REGIMES = ('btc_down', 'btc_flat', 'btc_up')
REGIME_CUT = 0.02             # BTC 24 h change beyond +-2%
CAL_MIN, CAL_MAX = 0.5, 2.5
MODEL_FORMAT = 1


def regime(btc_change_24h) -> str:
    if btc_change_24h is None or btc_change_24h != btc_change_24h:
        return 'btc_flat'
    return 'btc_down' if btc_change_24h <= -REGIME_CUT else 'btc_up' if btc_change_24h >= REGIME_CUT else 'btc_flat'


def sigma(closes, rv_bars=RV_BARS) -> float:
    """Volatility per bar: the RMS of the last rv_bars log returns (floored); the default with fewer than 3."""
    rets = [math.log(b / a) for a, b in zip(closes[:-1], closes[1:]) if a and b and a > 0 and b > 0][-rv_bars:]
    if len(rets) < 3:
        return SIGMA_DEFAULT
    return max(SIGMA_FLOOR, math.sqrt(sum(r * r for r in rets) / len(rets)))


def horizon_hours(h: str, hours_to_flat: float, model: str = 'cip') -> float:
    if h == 'flat':
        return max(hours_to_flat, 0.25)
    return float(MODELS[model]['hours'][h])


def baseline(sig: float, hours: float) -> list:
    """The random walk cone: log-return quantiles z * sigma * sqrt(hours)."""
    s = sig * math.sqrt(hours)
    return [z * s for z in NORMAL_Z]


def evaluate(model: dict | None, sig: float, h: str, hours: float, reg: str, bar_hours: float = 1) -> list:
    """The cone (log-return quantiles) for one horizon: the baseline scaled by the horizon's band factors and shifted
    by the regime's median lean (both 1 / 0 when the model has no selected head for it). bar_hours: the hours of one
    bar of sigma (1 for CIP; 24 for TAM / FAM daily bars)."""
    q = baseline(sig, hours / bar_hours)
    head = ((model or {}).get('heads') or {}).get(h) or {}
    inner, outer = head.get('inner', 1.0), head.get('outer', 1.0)
    lean = ((head.get('lean') or {}).get(reg) or 0.0) * sig * math.sqrt(hours / bar_hours)
    scale = [outer, inner, 1.0, inner, outer]
    return [lean + v * k for v, k in zip(q, scale)]


def to_prices(price: float, logq: list) -> dict:
    return {k: price * math.exp(v) for k, v in zip(TAU_KEYS, logq)}
