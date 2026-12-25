# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Trade settings, the trading directory layout and the mode gate. Ported from open_crypto broker/settings.py; the
settings keys are shared with oca_prod's trader.

Modes (owner 11/18: "in DEV will only use the virtual trader"): oca_public runs `off` or `virtual` only. paper and
live exist in production (oca_prod) only; check_mode refuses them here through oca_apis.brokers.registry.gate.
"""

from __future__ import annotations

import dataclasses
import json
import os
import re
from dataclasses import dataclass, field
from pathlib import Path

MODES = ('off', 'virtual')                 # DEV (oca_public)
PRODUCTION_MODES = ('off', 'virtual', 'paper', 'live')   # oca_prod
LIVE_ENABLED = False          # live trading is not part of this version; turning it on needs a code change
TRADING_DISABLED_ENV = 'OCA_TRADING_DISABLED'
LIVE_ENV = 'OCA_COINBASE_LIVE'

# Keys that must never appear in the settings file (secrets go in the environment only)
_SECRET_KEY = re.compile(r'key|secret|token|password', re.IGNORECASE)


class TradeConfigError(Exception):
    """A setting or mode problem: the trader refuses to run."""


@dataclass
class TradeSettings:
    """Trader limits, sized for $10k of capital and a $1000 weekly AGBRF goal; change them in trade_settings.json.
    The file's values apply to virtual (and paper in production); live runs on live_settings().

    peak_overlays (11/25, OSA's session overlays; oca_prod trade_settings.h): {"peak": {...}, "shoulder": {...},
    "off_peak": {...}, "weekend": {...}}, each layer only OVERLAY_KEYS; empty = off. The trader lays the layer of the
    hour over the settings at the start of each pass (with_peak_layer, peak_layer.py), after the regime overlay; live
    never takes one. Read from the file but kept out of the dataclass fields (the settings window's catalog)."""
    overlay = ''                            # not a setting: the regime overlay file laid over them ('' = none)
    peak_overlays = {}                      # not a field: the peak-hour layers (read only; see the docstring)
    peak_layer = ''                         # not a setting: the peak layer laid over these settings ('' = none)
    raw = {}                                # not a setting: the merged file + regime overlay keys (with_peak_layer)
    source = ''                             # not a setting: the settings file's path, for the messages
    max_position_dollars: float = 3300.0    # cost of one full position (all chunks) at the planned prices
    max_risk_per_trade: float = 200.0       # dollars lost (fees included) if the stop hits with every chunk filled
    max_total_exposure: float = 10000.0     # open positions + working buys, never above start-of-day cash
    max_open_positions: int = 3
    max_orders_per_day: int = 60            # every place / replace counts (checked before new entries only)
    max_daily_loss: float = 500.0           # realized + unrealized today, fees included; trips the kill switch
    min_day_trade_score: float = 45.0
    # The trader universe: the top coins by 24h dollar volume that pass the tradability gates
    max_volume_rank: int = 100
    max_spread_pct: float = 0.5
    min_depth_usd: float = 50000.0          # dollars within 2% of the price, on the thinner side of the book
    max_limit_drift_pct: float = 3.0        # refuse a buy limit more than this % above the last price
    require_peak_window: bool = True        # enter only inside the coin's peak hours (the CIP window)
    peak_window_pad_hours: int = 0          # widen each coin's peak window by this many hours on both sides
    entry_start: str = '00:00'              # US Eastern: no new entries outside entry_start..entry_end
    entry_end: str = '22:00'
    manage_end: str = '23:50'               # the cycle keeps managing orders until then
    flatten_at: str = '23:55'               # exit everything the trader opened
    weekend_trading: bool = True            # Sat/Sun at the plan's Size_Factor (half size)
    use_plan_size_factor: bool = True       # false: full size on weekends too (the plan's Size_Factor ignored)
    split_min_reward_risk: float = 1.5      # Reward_Risk for the split exit (half Target 1, half Target 2)
    ladder_min_reward_risk: float = 2.0     # Reward_Risk for the ladder exit (a quarter at each target)
    downtrend_gate: str = 'record'          # entry_gates.py: record (log only) / block (refuse; the owner's OK) / off
    regime_gate: str = 'record'             # entry_gates.py: no new longs in a bear regime: record / block (the owner's OK) / off
    max_losses_per_day: int = 0             # session limit (QSG / Aziz): no new entries after N losing trades today; 0 = off
    news_gate: str = 'record'               # entry_gates.py breaking_news: record / block (the owner's OK) / off
    similar_gate: str = 'record'            # similar.py: how similar past setups ended: record / block (the owner's OK) / off
    similar_min_n: int = 8                  # similar.py: block only with at least this many similar setups (and a loss)
    max_target1_pct: float = 0.0            # no exit target over the average cost + this % (a day's reach); 0 = off
    min_target_net_pct: float = 0.0         # Target 1 must clear the maker + taker fees by this % over the buy; 0 = off
    symbol_denylist: list = field(default_factory=list)
    max_api_errors: int = 5                 # consecutive broker errors trip the kill switch
    live_quote: str = 'USDC'                # live: the cash the account buys with, USD or USDC (orders then go
                                            # to the coin's -USDC product, e.g. SOL-USDC for the plan's SOL-USD)
    # The virtual account (virtual.py: the realistic fill model on Coinbase bars)
    virtual_cash: float = 10000.0           # cash the virtual account starts with
    maker_fee_pct: float = 0.40             # Coinbase Advanced Trade fee tier: resting limit orders
    taker_fee_pct: float = 0.60             # stops and market orders
    slippage_pct: float = 0.05              # a stop or market order fills this much worse than its price
    min_order_dollars: float = 10.0         # smaller exit chunks are merged
    # The virtual fill model (virtual.py, OSA's virtual broker carried over to crypto). Deterministic: the one random
    # draw (a touched limit) is seeded by the order id and the bar.
    virtual_min_bar_volume_usd: float = 1000.0   # a bar with less dollar volume fills nothing
    virtual_max_spread_pct: float = 1.0          # limits don't fill while the book (or the bar proxy) is wider
    virtual_spread_pct: float = 0.05             # the spread when no book snapshot is known
    virtual_fast_range_atr: float = 4.0          # a bar over this x ATR is a fast market: limit entries don't fill
    virtual_through_pct: float = 0.05            # a limit fills when price trades this % through it ...
    virtual_touch_fill_prob: float = 0.3         # ... a bar that only touches it fills with this chance
    virtual_participation_pct: float = 10.0      # an order fills at most this % of a bar's volume; the rest works
    virtual_weekend_liquidity_factor: float = 0.6   # weekends: participation and touch chance x this
    virtual_gap_minutes: int = 15                # a gap this long between bars is an outage (no fills in it)
    virtual_max_order_pct_adv: float = 1.0       # refuse an order over this % of the 24 h volume
    virtual_max_through_pct: float = 5.0         # Coinbase limit price protection: refuse a limit this far through
    virtual_api_fail_pct: float = 0.0            # % of order calls that fail as an API error (rate / timeout)
    # Futures shorts (shorts.py, phase 10): Coinbase US futures, the virtual futures broker only in DEV
    short_min_score: float = 50.0               # CIP score of a SHORT WATCH candidate to short
    short_max_positions: int = 2
    short_risk_per_trade: float = 100.0         # dollars lost if the stop hits (fees included)
    short_max_margin: float = 3000.0            # margin posted for all shorts together
    short_max_daily_loss: float = 300.0         # realized + open, today: no new shorts past it
    futures_fee_pct: float = 0.05               # Coinbase futures fee, % of the notional per side (an estimate)
    virtual_futures_cash: float = 10000.0       # the virtual futures account's starting collateral
    short_cooldown_days: int = 0                # no new short on a coin stopped out today or in the N days before; 0 = off
    short_reanchor_exit: bool = False           # an entry filled away from its trigger moves the exit's stop and target by as much
    # Profit fixes (owner 12/08: "lets get all fixes build, testing and installed today"; oca_prod 35d969a)
    single_entry: bool = False                  # one buy per trade (a scale_in ladder becomes one full-size buy; no averaging down)
    min_net_reward_risk: float = 0.0            # Target 1's net gain (after the fee round trip, under max_target1_pct) must be
                                                # at least this many times the stop's net loss; 0 = off
    stop_on_close: bool = False                 # virtual.py: a bracket stop acts on a 5 minute close under it, not the first touch
    stop_backstop_pct: float = 3.0              # ... with a hard stop this many percent under the stop price; 0 = none
    ai_no_rules: bool = False                   # an AI policy core's own plan rows skip every preset filter and gate (owner 12/08)
    ai_order_keep_min: int = 0                  # an AI policy core keeps a working buy its newest plan left out this many minutes
    ai_shorts: bool = False                     # 12/09: an AI policy core's trade plan may name shorts on the perpetual coins,
                                                # opened by its short book (oca_winter cycle); the owner's switch (never self-tuned)
    # Early signals (12/08 study, early_signals.py): off (default) / record / block
    chase_gate: str = 'off'                     # no long after chase_max_change_24h in 24h, or a chase_volume_x hour without buyers
    chase_max_change_24h: float = 0.10
    chase_volume_x: float = 3.0
    flow_gate: str = 'off'                      # a long needs prints >= flow_min_buy_share buys and 2% bid/ask depth >= flow_min_book_ratio
    flow_min_buy_share: float = 0.60
    flow_min_book_ratio: float = 2.47
    flow_window_min: int = 60
    btc_gate: str = 'off'                       # no long after BTC fell btc_drop_4h_pct over 4 hourly bars, or in no_long_start..no_long_end ET
    btc_drop_4h_pct: float = 3.0
    no_long_start: str = ''
    no_long_end: str = ''
    unlock_gate: str = 'off'                    # no long from unlock_days_before days ahead of an etc/oca_unlocks.json unlock
    unlock_days_before: int = 7
    # Fast moves and outages (the 12/23 simulator night): act (default) / record / off
    btc_crash_cancel: str = 'act'               # BTC btc_crash_pct under its high of the last btc_crash_min minutes: cancel the working buys, no new ones
    btc_crash_pct: float = 2.0
    btc_crash_min: int = 60
    news_exit: str = 'act'                      # sell a held coin at the market on a bearish weight 3 hack / delisting / insolvency headline
    bars_net_budget_sec: int = 30               # a cycle's seconds of bar downloads, then market_follow's cache (also after a failed download); 0 = no cap
    # TAM / FAM hold trading (hold_trader.py): each model's plans followed on its own virtual account
    hold_virtual_cash: float = 25000.0          # each model's virtual account starts with this cash
    hold_plan_dollars: float = 2500.0           # a plan's full size in dollars (its entry, adds and sells are parts of it)
    # AGBRF, the adjustable goal based risk factor (agbrf.py): risk per trade and when to stop, from a goal
    goal_enabled: bool = True
    goal_period: str = 'weekly'             # daily / weekly / monthly / yearly
    goal_amount: float = 1000.0             # dollars to make per period
    goal_base_capital: float = 10000.0      # capital the goal is set for; less capital lowers the goal
    goal_start: str = ''                    # YYYY-MM-DD the goal accounting starts ('' = the first ledger)
    goal_trades_per_day: int = 3            # entries a day: sizes the risk and caps new entries (overtrading)
    goal_win_rate: float = 0.5              # assumed share of winning trades
    goal_reward_risk: float = 1.5           # assumed average win / average loss
    goal_min_risk: float = 10.0             # floor of the risk per trade while trading is allowed
    goal_max_risk_pct: float = 2.0          # cap of the risk per trade, % of current capital (and max_risk_per_trade)
    goal_max_day_multiple: float = 2.0      # today's target at most this times the plain daily share
    goal_max_carryover_pct: float = 50.0    # most of the goal an excess can carry into the next period
    goal_stop_on_day_target: bool = True    # also stop for the day once today's share is made
    goal_min_capital_pct: float = 50.0      # no new entries while capital is under this % of the base capital
    # Live (real money) replaces every risk setting (RISK_KEYS) with its default here, then these live_* limits:
    # trade_settings.json can make paper aggressive, and none of that reaches a live order. Sized for $5000 of the
    # Coinbase account (owner 2026-10-26: $5000 of the $8600 USDC, $100 a day, $250 daily loss cap).
    live_max_position_dollars: float = 1700.0
    live_max_risk_per_trade: float = 75.0
    live_max_total_exposure: float = 5000.0     # never more than this in use, whatever the account holds
    live_max_open_positions: int = 3
    live_max_orders_per_day: int = 60
    live_max_daily_loss: float = 250.0          # trips the kill switch
    live_min_day_trade_score: float = 45.0
    live_goal_period: str = 'daily'
    live_goal_amount: float = 100.0
    live_goal_base_capital: float = 5000.0
    live_max_order_dollars: float = 300.0       # one live order never over this many dollars (only the live Coinbase
                                                # broker enforces it, in production; DEV never trades live)
    live_max_orders_per_minute: int = 10        # live broker only: every order sent to Coinbase (closes too) counts; the
                                                # next one in the same 60 s is refused (a runaway loop stops); ceiling 30

    def live_settings(self) -> 'TradeSettings':
        """The settings live mode runs with: the code defaults of every risk setting, then the live_* limits.
        Fees, live_quote, the deny list and the flatten times stay shared with virtual."""
        base = TradeSettings()
        values = {k: getattr(base, k) for k in RISK_KEYS}
        values.update(max_position_dollars=self.live_max_position_dollars,
                      max_risk_per_trade=self.live_max_risk_per_trade,
                      max_total_exposure=self.live_max_total_exposure,
                      max_open_positions=self.live_max_open_positions,
                      max_orders_per_day=self.live_max_orders_per_day, max_daily_loss=self.live_max_daily_loss,
                      min_day_trade_score=self.live_min_day_trade_score, goal_period=self.live_goal_period,
                      goal_amount=self.live_goal_amount, goal_base_capital=self.live_goal_base_capital)
        out = dataclasses.replace(self, **values)
        out.overlay = ''            # live never takes a regime overlay (it holds only risk keys, reset above)
        out.peak_overlays, out.peak_layer = {}, ''   # nor a peak layer
        return out

    def for_mode(self, mode: str) -> 'TradeSettings':
        return self.live_settings() if mode == 'live' else self

    @classmethod
    def load(cls, path: Path | None, state: str | None = None) -> 'TradeSettings':
        """Defaults, overridden by the JSON file when it exists, then (with a regime state) by
        trade_settings_<state>.json next to it when that exists (regime v2 overlays, 11/24: risk keys only, so live,
        which resets them, never takes an overlay). Unknown or secret-like keys are refused."""
        op = overlay_path(path, state)
        have_overlay = op is not None and op.exists()
        if (path is None or not Path(path).exists()) and not have_overlay:
            return cls()
        data = {}
        if path is not None and Path(path).exists():
            try:
                data = json.loads(Path(path).read_text())
            except (OSError, ValueError) as error:
                raise TradeConfigError(f"cannot read {path}: {error}") from error
            if not isinstance(data, dict):
                raise TradeConfigError(f"{path} must hold a JSON object")
        if have_overlay:
            try:
                over = json.loads(op.read_text())
            except (OSError, ValueError) as error:
                raise TradeConfigError(f"cannot read {op}: {error}") from error
            if not isinstance(over, dict):
                raise TradeConfigError(f"{op} must hold a JSON object")
            not_risk = sorted(k for k in over if k not in OVERLAY_KEYS)
            if not_risk:
                raise TradeConfigError(f"{op} may hold only risk and short settings, not: {', '.join(not_risk)}")
            data.update(over)
        out = cls.parse(data, path)
        out.overlay = op.name if have_overlay else ''
        out.raw, out.source = dict(data), str(path)
        return out

    def with_peak_layer(self, layer: str) -> 'TradeSettings':
        """These settings with peak_overlays[layer] laid over them (themselves when the layer is not set); raises
        TradeConfigError on a bad value."""
        if not layer or layer not in self.peak_overlays:
            out = dataclasses.replace(self)
            out.overlay, out.peak_overlays, out.raw, out.source = self.overlay, self.peak_overlays, self.raw, self.source
            out.peak_layer = ''
            return out
        data = dict(self.raw)
        data.update(self.peak_overlays[layer])
        out = type(self).parse(data, f"{self.source} (peak_overlays.{layer})")
        out.overlay, out.raw, out.source, out.peak_layer = self.overlay, self.raw, self.source, layer
        return out

    @classmethod
    def parse(cls, data: dict, path) -> 'TradeSettings':
        """The settings of a merged JSON object (unknown or secret-like keys are refused)."""
        data = dict(data)
        secret = [k for k in data if _SECRET_KEY.search(k)]
        if secret:
            raise TradeConfigError(f"{path} must not hold credentials ({', '.join(secret)}); "
                                   "use the environment instead")
        if 'paper_cash' in data:                 # the old name (open_crypto's file): the virtual account's cash
            if 'virtual_cash' not in data:
                data['virtual_cash'] = data['paper_cash']
            del data['paper_cash']
        peak = data.pop('peak_overlays', None)
        if peak is not None:
            check_peak_overlays(peak, path)
        known = {f.name for f in dataclasses.fields(cls)}
        unknown = sorted(set(data) - known)
        if unknown:
            raise TradeConfigError(f"unknown settings in {path}: {', '.join(unknown)}")
        out = cls(**data)
        if out.downtrend_gate not in ('record', 'block', 'off'):
            raise TradeConfigError(f"downtrend_gate must be record, block or off, not {out.downtrend_gate!r}")
        if not isinstance(out.max_losses_per_day, int) or isinstance(out.max_losses_per_day, bool) \
                or out.max_losses_per_day < 0:
            raise TradeConfigError('max_losses_per_day must be 0 (off) or more')
        if not isinstance(out.short_cooldown_days, int) or isinstance(out.short_cooldown_days, bool) \
                or out.short_cooldown_days < 0:
            raise TradeConfigError('short_cooldown_days must be 0 (off) or more')
        for k in ('max_target1_pct', 'min_target_net_pct'):
            v = getattr(out, k)
            if isinstance(v, bool) or not isinstance(v, (int, float)) or v != v or v < 0 or v == float('inf'):
                raise TradeConfigError(f'{k} must be 0 (off) or more')
        if out.news_gate not in ('record', 'block', 'off'):
            raise TradeConfigError(f"news_gate must be record, block or off, not {out.news_gate!r}")
        if out.similar_gate not in ('record', 'block', 'off'):
            raise TradeConfigError(f"similar_gate must be record, block or off, not {out.similar_gate!r}")
        if not isinstance(out.similar_min_n, int) or isinstance(out.similar_min_n, bool) or out.similar_min_n < 1:
            raise TradeConfigError('similar_min_n must be 1 or more')
        for g in (out.chase_gate, out.flow_gate, out.btc_gate, out.unlock_gate):
            if g not in ('record', 'block', 'off'):
                raise TradeConfigError('chase_gate, flow_gate, btc_gate and unlock_gate must be record, block or off, '
                                       f'not {g!r}')
        for k in ('btc_crash_cancel', 'news_exit'):
            if getattr(out, k) not in ('act', 'record', 'off'):
                raise TradeConfigError(f'{k} must be act, record or off, not {getattr(out, k)!r}')
        if isinstance(out.btc_crash_pct, bool) or not isinstance(out.btc_crash_pct, (int, float)) \
                or not 0 < out.btc_crash_pct < 100:
            raise TradeConfigError('btc_crash_pct must be over 0 and under 100')
        if not isinstance(out.btc_crash_min, int) or isinstance(out.btc_crash_min, bool) or out.btc_crash_min < 15:
            raise TradeConfigError('btc_crash_min must be 15 or more')
        if not isinstance(out.bars_net_budget_sec, int) or isinstance(out.bars_net_budget_sec, bool) \
                or out.bars_net_budget_sec < 0:
            raise TradeConfigError('bars_net_budget_sec must be 0 (no cap) or more')
        if out.flow_window_min < 5:
            raise TradeConfigError('flow_window_min must be 5 or more')
        if out.unlock_days_before < 0:
            raise TradeConfigError('unlock_days_before must be 0 or more')
        if out.regime_gate not in ('record', 'block', 'off'):
            raise TradeConfigError(f"regime_gate must be record, block or off, not {out.regime_gate!r}")
        out.symbol_denylist = [_product(s) for s in out.symbol_denylist]
        out.peak_overlays = peak if peak is not None else {}
        return out


def overlay_path(path, state):
    """trade_settings_<state>.json next to the settings file (None without a path or a state)."""
    if path is None or not state:
        return None
    return Path(path).parent / f'trade_settings_{state}.json'


# The settings that size, gate or pace entries. Live mode never takes them from trade_settings.json (live_settings).
RISK_KEYS = ('max_position_dollars', 'max_risk_per_trade', 'max_total_exposure', 'max_open_positions',
             'max_orders_per_day', 'max_daily_loss', 'min_day_trade_score', 'max_volume_rank', 'max_spread_pct',
             'min_depth_usd', 'max_limit_drift_pct', 'require_peak_window', 'peak_window_pad_hours', 'entry_start',
             'entry_end', 'weekend_trading', 'use_plan_size_factor', 'split_min_reward_risk',
             'ladder_min_reward_risk', 'goal_enabled', 'goal_period', 'goal_amount', 'goal_base_capital',
             'goal_start', 'goal_trades_per_day', 'goal_win_rate', 'goal_reward_risk', 'goal_min_risk',
             'goal_max_risk_pct', 'goal_max_day_multiple', 'goal_max_carryover_pct', 'goal_stop_on_day_target',
             'goal_min_capital_pct', 'downtrend_gate', 'regime_gate', 'max_losses_per_day', 'similar_gate',
             'similar_min_n', 'news_gate')
# A regime overlay (trade_settings_<state>.json) may set the risk keys and the virtual futures short book's keys;
# live runs never read an overlay.
OVERLAY_KEYS = RISK_KEYS + ('short_min_score', 'short_max_positions', 'short_risk_per_trade', 'short_max_daily_loss')


PEAK_LAYERS = ('peak', 'shoulder', 'off_peak', 'weekend')


def check_peak_overlays(po, path) -> None:
    """peak_overlays: an object of layers (PEAK_LAYERS), each an object of OVERLAY_KEYS only."""
    if not isinstance(po, dict):
        raise TradeConfigError(f"{path}: peak_overlays must be an object of layers (peak, shoulder, off_peak, weekend)")
    for name, layer in po.items():
        if name not in PEAK_LAYERS:
            raise TradeConfigError(f"{path}: unknown peak_overlays layer '{name}' (peak, shoulder, off_peak, weekend)")
        if not isinstance(layer, dict):
            raise TradeConfigError(f"{path}: peak_overlays.{name} must be an object of settings")
        bad = sorted(k for k in layer if k not in OVERLAY_KEYS)
        if bad:
            raise TradeConfigError(f"{path}: peak_overlays.{name} may hold only risk and short settings, not: "
                                   f"{', '.join(bad)}")


def _product(text) -> str:
    s = str(text).strip().upper()
    return s if '-' in s else f"{s}-USD"


@dataclass
class TradePaths:
    """$OCA_DATA/trading: the settings file, kill switch, lock and ledgers; the trader page in screeners/cip/trader."""
    data_dir: Path

    @property
    def root(self) -> Path:
        return self.data_dir / 'trading'

    @property
    def settings_file(self) -> Path:
        return self.root / 'trade_settings.json'

    @property
    def kill_file(self) -> Path:
        return self.root / 'KILL'

    def lock_file(self, mode: str) -> Path:
        """One trader run at a time per mode (<mode dir>/trader.lock): the virtual and live preview units run in the
        same minute and never share state (11/20: one lock for every mode made live preview skip 225 of 260 cycles)."""
        return self.mode_dir(mode) / 'trader.lock'

    def mode_dir(self, mode: str) -> Path:
        return self.root / 'coinbase' / mode

    def ledger_file(self, mode: str, day) -> Path:
        return self.mode_dir(mode) / f"{day:%Y-%m-%d}.jsonl"

    def account_file(self, mode: str) -> Path:
        """The virtual account: cash, positions, orders."""
        return self.mode_dir(mode) / 'account.json'

    def plan_file(self) -> Path:
        return self.data_dir / 'screeners' / 'cip' / 'reports' / 'cip_daytrade_top10.csv'

    @property
    def report_dir(self) -> Path:
        """The trader page, uploaded to the website (screeners/cip/trader)."""
        return self.data_dir / 'screeners' / 'cip' / 'trader'

    def create(self, mode: str) -> None:
        self.mode_dir(mode).mkdir(parents=True, exist_ok=True)


def trading_disabled(env=None) -> bool:
    env = os.environ if env is None else env
    return env.get(TRADING_DISABLED_ENV, '').strip() not in ('', '0')


def check_mode(mode: str, env=None) -> None:
    """Raise TradeConfigError unless the mode may run here: DEV runs off or virtual only (the live gate)."""
    env = os.environ if env is None else env
    if mode not in PRODUCTION_MODES:
        raise TradeConfigError(f"unknown mode {mode!r}")
    if trading_disabled(env):
        raise TradeConfigError(f"{TRADING_DISABLED_ENV} is set")
    if mode == 'off':
        return
    from oca_apis.brokers import base, registry
    try:
        registry.gate(mode, 'virtual' if mode == 'virtual' else 'coinbase')
    except base.ModeRefused as error:
        raise TradeConfigError(str(error)) from error
