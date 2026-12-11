# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Safety limits and the kill switch. Pure checks except the kill file itself."""

from __future__ import annotations

import datetime
import json
import os
from pathlib import Path

from .ledger import DayState
from .settings import TRADING_DISABLED_ENV, trading_disabled
from .strategy import num


def hhmm(text: str) -> datetime.time:
    h, m = text.split(':')
    return datetime.time(int(h), int(m))


def in_window(now: datetime.datetime, start: str, end: str) -> bool:
    return hhmm(start) <= now.time() < hhmm(end)


def hour_of_week(now: datetime.datetime) -> int:
    """US Eastern hour of the week, Monday 00:00 = 0 (oca_market.sessions.hour_of_week)."""
    return now.weekday() * 24 + now.hour


def in_peak_window(now: datetime.datetime, start_how, end_how, pad_hours: int = 0) -> bool | None:
    """Whether now is inside the coin's peak window [start, end) of hours of the week (wrapping the week),
    widened by pad_hours on both sides. None when the plan has no window."""
    s, e = num(start_how), num(end_how)
    if s is None or e is None:
        return None
    how, s, e = hour_of_week(now), int(s), int(e)
    if pad_hours > 0 and s != e:                # s == e is the whole week already
        if (e - s) % 168 + 2 * pad_hours >= 168:
            return True
        s, e = (s - pad_hours) % 168, (e + pad_hours) % 168
    return s <= how < e if s < e else (how >= s or how < e)


def check_entry(intents: list, row: dict, state: DayState, settings, cash: float | None, prices: dict,
                fee_pct: float = 0.0, reentry: bool = False) -> list[str]:
    """Reasons to refuse a new position (empty means it may be placed). reentry: an AI entry placed again at its
    plan's new buy (not refused as already traded today)."""
    reasons = []
    if not intents:
        return ['position size rounds to nothing']
    product = intents[0].product
    cost = sum(i.base_size * (i.limit_price or 0) for i in intents)
    if product in state.products_traded() and not reentry:
        reasons.append('already traded today')
    working = {o['product'] for o in state.open_orders(purpose='entry')}
    if len(set(state.held()) | working) >= settings.max_open_positions:
        reasons.append(f"{settings.max_open_positions} positions already open or working")
    if state.placed + len(intents) > settings.max_orders_per_day:
        reasons.append(f"would pass {settings.max_orders_per_day} orders today")
    if cost > settings.max_position_dollars + 0.01:
        reasons.append(f"cost {cost:.2f} over the {settings.max_position_dollars:.2f} position limit")
    exposure_cap = settings.max_total_exposure
    if state.start_cash is not None:
        exposure_cap = min(exposure_cap, state.start_cash)
    if state.exposure(prices) + cost > exposure_cap + 0.01:
        reasons.append(f"exposure would pass {exposure_cap:.2f}")
    if cash is not None and cost * (1 + fee_pct / 100) > cash + 0.01:
        reasons.append(f"cost {cost:.2f} plus fees over the cash available {cash:.2f}")
    last = prices.get(product)
    top = max(i.limit_price or 0 for i in intents)
    if last and top > last * (1 + settings.max_limit_drift_pct / 100):
        reasons.append(f"buy limit {top:.6g} is more than {settings.max_limit_drift_pct}% above "
                       f"the last price {last:.6g}")
    stop = num(row.get('Stop_Exit'))
    if last and stop and last <= stop:
        reasons.append(f"the last price {last:.6g} is at or under the stop {stop:.6g}")
    return reasons


def auto_trip_reason(state: DayState, settings, prices: dict, positions: dict | None) -> str:
    """Why the kill switch should trip on its own now, or ''."""
    pnl = state.day_pnl(prices)
    if pnl <= -abs(settings.max_daily_loss):
        return f"daily loss {pnl:.2f} reached the {settings.max_daily_loss:.2f} limit"
    if state.error_streak >= settings.max_api_errors:
        return f"{state.error_streak} broker errors in a row"
    if positions is not None:
        for product, h in state.held().items():
            have = positions.get(product, 0.0)
            if have + 1e-9 * max(1.0, h.qty) < h.qty * (1 - 1e-6):
                return f"position mismatch: the ledger holds {h.qty:.8g} {product}, the account shows {have:.8g}"
    return ''


class KillSwitch:
    """$OCA_DATA/trading/KILL: while it exists no new orders are placed. Cleared only by hand."""

    def __init__(self, path: Path, env=None):
        self.path = Path(path)
        self.env = env

    def tripped(self) -> bool:
        return self.path.exists() or trading_disabled(os.environ if self.env is None else self.env)

    def reason(self) -> str:
        if not self.path.exists():
            return f'{TRADING_DISABLED_ENV} is set' if self.tripped() else ''
        try:
            data = json.loads(self.path.read_text())
            return f"{data.get('reason', '?')} (at {data.get('time', '?')})"
        except (OSError, ValueError):
            return 'kill file present'

    def trip(self, reason: str, now: datetime.datetime) -> None:
        self.path.parent.mkdir(parents=True, exist_ok=True)
        if not self.path.exists():
            self.path.write_text(json.dumps({'reason': reason, 'time': now.isoformat(timespec='seconds')}) + '\n')

    def clear(self) -> str:
        reason = self.reason()
        if self.path.exists():
            self.path.unlink()
        return reason
