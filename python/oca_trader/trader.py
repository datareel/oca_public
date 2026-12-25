# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The trader cycle: read the day trade plan, refresh the 5 minute reads, update the account, sync our
orders, place exits for what we hold, enter new positions inside each coin's peak hours, and flatten at
23:55 ET.

One cycle runs per cron call (every 5 minutes, 24/7). All state lives in the day's ledger, so a crash or
a re-run picks up where it left off, and the deterministic client_order_ids stop duplicate orders. The
trading day is the US Eastern calendar day: everything the trader opened is sold by the flatten.
"""

from __future__ import annotations

import dataclasses
import datetime
import logging
import os
import time
from pathlib import Path

import pandas as pd

from . import agbrf, early_signals as early, entry_gates, human, peak_layer, planner, risk, similar, strategy
from .ledger import Ledger
from .virtual import BrokerError
from .settings import TradePaths, TradeSettings
from .strategy import num

log = logging.getLogger('oca_trader')

# The plan levels kept with the position, so exits still work if the coin drops off a later top 10
LEVEL_KEYS = ('Buy_Start', 'Add_Price', 'Stop_Exit', 'Average_Entry', 'Sell_Target_1', 'Sell_Target_2',
              'Sell_Target_3', 'Sell_Target_4', 'Reward_Risk', 'Direction', 'Collapse_Risk', 'Size_Factor')
READ_KEYS = ('Entry_Style', 'Intraday_Trend', 'Higher_Low', 'Intraday_Last', 'Daily_Trend', 'Collapse_Risk',
             'Day_Trade_Score', 'Entry_Window', 'Market_Character')


def read_plan(path) -> list[dict]:
    """The day trade top 10 rows, best first, or [] when the file is missing or unreadable."""
    try:
        df = pd.read_csv(path, float_precision='round_trip')
    except (OSError, ValueError):
        return []
    if 'Product' not in df.columns:
        return []
    if 'DT_Rank' in df.columns:
        df = df.sort_values('DT_Rank')
    rows = df.to_dict('records')
    for r in rows:
        r['Product'] = str(r['Product']).strip().upper()
    return rows


class Trader:
    def __init__(self, mode: str, settings: TradeSettings, paths: TradePaths, broker, plan_file,
                 bars_loader=None, clock=None, kill=None, sleep=time.sleep):
        self.mode, self.settings, self.paths, self.broker = mode, settings, paths, broker
        self.plan_file = plan_file
        self.bars_loader = bars_loader          # product -> recent 5 minute bars, or None
        self.clock = clock                      # -> naive datetime in US Eastern
        self.now = clock()
        self.day = self.now.date()
        self.ledger = Ledger(paths.ledger_file(mode, self.day), clock=clock)
        self.kill = kill or risk.KillSwitch(paths.kill_file)
        self.sleep = sleep
        self._goal_history = None               # AGBRF history of the past days, read once per run
        self._controls = {'pause': None, 'coins': {}}   # today's human controls (human.py), read each cycle
        self.round_trip_fee = settings.maker_fee_pct + settings.taker_fee_pct
        self.base_settings = settings           # the settings before the peak layer (_apply_peak_layer)
        self._peak_error, self._last_peak_error = '', ''
        from .manual import ManualTrader       # a person's tickets, worked after each cycle (manual.py)
        self.manual = ManualTrader(mode, settings, paths, broker, clock, bars_loader, self.kill)

    # ---- commands ----

    def cycle(self) -> str:
        """One cycle, then the manual tickets (manual.py: 24/7, never flattened). Returns the trader's one-line
        summary (the manual work is in the manual ledger)."""
        out = self._trader_cycle()
        self.work_manual()
        return out

    def work_manual(self) -> str:
        """The manual tickets: a broker error there is the manual ledger's, never the trader's error streak."""
        try:
            return self.manual.work()
        except BrokerError as error:
            self.manual.ledger.append('error', message=str(error)[:300], code=error.code)
            return f"manual: broker error {error}"

    def _apply_peak_layer(self) -> None:
        """peak_overlays: the layer of this hour (peak_layer.py) over the settings the trader started with, every
        pass (oca_prod trader.h apply_peak_layer)."""
        base = self.base_settings
        if not base.peak_overlays:
            return
        layer = peak_layer.peak_layer_for(
            peak_layer.peak_activity(self.paths.data_dir / 'screeners' / 'cip' / 'reports' / 'cip_peak_hours.csv'),
            risk.hour_of_week(self.now), 'weekend' in base.peak_overlays)
        self._peak_error = ''
        try:
            self.settings = base.with_peak_layer(layer)
        except Exception as error:      # noqa: BLE001 (C++: catch std::exception)
            self.settings = base
            self._peak_error = str(error)

    def _apply_agent_policy(self) -> None:
        """An AI policy core (oca_cores/agent.py policy_on, owner 11/27: "the trader enforces the agent's own caps from
        that file as its only limits"; oca_prod trader.h apply_agent_policy): virtual only; the caps of
        agent/policy.json replace the settings' limits, a missing cap is no limit but the account's cash. The daily loss
        and trade caps refuse new entries (_enter) instead of tripping the kill switch, so the learner starts again the
        next day."""
        cfg = getattr(self, 'agent_cfg', None)
        self.policy_mode = False
        if cfg is None or not cfg.get('own_trades') or self.mode != 'virtual':
            return
        from oca_cores import agent as core_agent
        if not core_agent.policy_on(str(self.paths.data_dir)):
            return
        self.policy_mode = True
        self.policy_caps = core_agent.load_policy(str(self.paths.data_dir))['caps']
        nolim = 1e15
        self.settings = dataclasses.replace(
            self.settings, max_position_dollars=self.policy_cap('max_position_dollars', nolim),
            max_risk_per_trade=self.policy_cap('max_risk_per_trade', nolim),
            max_total_exposure=self.policy_cap('max_total_exposure', nolim),
            max_open_positions=int(self.policy_cap('max_open_positions', 1e9)),
            max_losses_per_day=int(self.policy_cap('max_losses_per_day', 0)), max_daily_loss=nolim,
            max_orders_per_day=1000000000, goal_enabled=False)

    def policy_cap(self, k: str, dflt: float) -> float:
        v = (getattr(self, 'policy_caps', None) or {}).get(k)
        return float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else dflt

    def _ai_policy_row(self, row) -> bool:
        return getattr(self, 'policy_mode', False) and bool(row) and row.get('Model') == 'ai_trader'

    def _ai_reentry_ok(self, product: str, row: dict, state) -> bool:
        """A policy core's AI row may enter a coin again after its last trade closed, once per newer plan (not while it
        is held or working): the plan time of the coin's last entry differs from the row's."""
        if not self._ai_policy_row(row) or product in state.held() or state.open_orders(product):
            return False
        plan = str(row.get('AI_Plan') or '')
        if not plan:
            return False
        last = ''
        for r in self.ledger.records:
            if r['event'] == 'entry_mode' and r.get('product') == product:
                last = str(r['ai_plan']) if r.get('ai_plan') is not None else ''
        return last != plan

    def _trades_today(self) -> int:
        """The agent's trades today (its trades-a-day cap): entries that filled, each first chunk (leg b1, any reprice
        or re-entry suffix) once; an unfilled, cancelled or repriced buy is no trade."""
        ids = set()
        for r in self.ledger.records:
            cid = r.get('client_order_id')
            if r['event'] != 'status' or cid is None or 'b1' not in str(cid) or not (r.get('filled_qty') or 0) > 0:
                continue
            ids.add(str(cid))
        return len(ids)

    def _entries_today(self, product: str = '') -> int:
        return sum(1 for r in self.ledger.records
                   if r['event'] == 'entry_mode' and (not product or r.get('product') == product))

    def _trader_cycle(self) -> str:
        self._apply_peak_layer()
        self._apply_agent_policy()
        if self.now.time() >= risk.hhmm(self.settings.flatten_at):
            state = self.ledger.state()
            if state.flattened and not state.held() and not state.open_orders():
                return 'after the flatten: the next trading day starts at midnight ET'
            return self.flatten()
        if self.now.time() >= risk.hhmm(self.settings.manage_end):
            return f"after the manage window: waiting for the {self.settings.flatten_at} flatten"
        try:
            return self._cycle()
        except BrokerError as error:
            return self._broker_error(error)

    def flatten(self, reason: str = 'end of day') -> str:
        """Cancel every open order we own, then market-sell what we hold. Never touches other coins."""
        try:
            state = self.ledger.state()
            products = set(state.held()) | {o['product'] for o in state.open_orders()}
            if products:
                self.broker.update(self._bars(sorted(products)))
            self._sync()
            for o in self.ledger.state().open_orders():
                if o['purpose'] != 'flatten':
                    self._cancel(o, reason)
            for _ in range(5):                   # wait for the cancels before selling the same coins
                self._sync()
                if not [o for o in self.ledger.state().open_orders() if o['purpose'] != 'flatten']:
                    break
                self.sleep(2)
            state = self.ledger.state()
            sold = []
            for product, h in state.held().items():
                if state.open_orders(product, 'flatten'):
                    continue
                version = 1 + sum(1 for o in state.orders.values()
                                  if o['product'] == product and o['purpose'] == 'flatten')
                self._place(planner.flatten_intent(product, h.qty, self.day, version))
                sold.append(f"{product} {h.qty:.8g}")
            self.ledger.append('flattened', reason=reason, sold=sold)
            state = self.ledger.state()
            return (f"flatten ({reason}): " + (', '.join(sold) if sold else 'nothing held')
                    + f"; day P&L {state.day_pnl():.2f} (fees {state.fees():.2f})")
        except BrokerError as error:
            return self._broker_error(error)

    def trip(self, reason: str, flatten: bool = False) -> str:
        """Trip the kill switch: no new buys; cancel working entries; with flatten, exit everything."""
        self.kill.trip(reason, self.now)
        self.ledger.append('kill', reason=reason)
        log.warning("KILL SWITCH: %s", reason)
        if flatten:
            return self.flatten(f"kill: {reason}")
        try:
            for o in self.ledger.state().open_orders(purpose='entry'):
                self._cancel(o, 'kill switch')
        except BrokerError as error:     # recorded, not re-tripped (the switch is already on)
            self.ledger.append('error', message=str(error), status=error.status, code=error.code)
            return f"kill switch tripped: {reason}; cancelling entries failed: {error}"
        return f"kill switch tripped: {reason}"

    def status(self) -> dict:
        state = self.ledger.state()
        return {'mode': self.mode, 'day': str(self.day), 'kill': self.kill.reason() or 'clear',
                'account': self.broker.account_id() if self.broker else None,
                'cash': self.broker.cash() if self.broker else None,
                'start_cash': state.start_cash, 'orders_today': state.placed,
                'open_orders': [(o['product'], o['leg'], o['side'], o['order_type'], o['base_size'],
                                 o.get('limit_price'), o.get('stop_price'), o['status']) for o in state.open_orders()],
                'held': {p: (h.qty, round(h.avg_cost, 8)) for p, h in state.held().items()},
                'entry_modes': state.entry_modes, 'exit_modes': state.exit_modes,
                'day_pnl': round(state.day_pnl(), 2), 'fees': round(state.fees(), 2),
                'goal': self.goal_plan(state, {}, record=False).summary() if self.settings.goal_enabled else 'off'}

    def goal_plan(self, state=None, prices=None, record: bool = True):
        """The AGBRF plan right now (None when goals are off). Recorded in the ledger when it changes."""
        if not self.settings.goal_enabled:
            return None
        state = state or self.ledger.state()
        if self._goal_history is None:
            past = agbrf.ledger_day_pnls(self.paths.mode_dir(self.mode), self.day)
            self._goal_history = agbrf.fold(past, self.day, self.settings)
        # an entry counts once it fills or while its buy is working; a buy cancelled unfilled gives it back
        entries = {p for p, h in state.holdings.items() if h.bought > 0}
        entries |= {o['product'] for o in state.open_orders(purpose='entry')}
        gp = agbrf.plan(self.settings, self.day, self._goal_history, state.day_pnl(prices), len(entries))
        if record:
            last = next((r for r in reversed(self.ledger.records) if r['event'] == 'goal'), None)
            if last is None or (last.get('risk_per_trade'), last.get('stop')) != (gp.risk_per_trade, gp.stop):
                self.ledger.append('goal', **gp.record())
        return gp

    def goal_projection(self) -> str:
        """Today's AGBRF plan and the risk per trade grid for the rest of the period."""
        if not self.settings.goal_enabled:
            return 'AGBRF goals are off (goal_enabled false in trade_settings.json)'
        gp = self.goal_plan(record=False)
        return gp.summary() + '\n\n' + agbrf.format_projection(
            agbrf.projection(self.settings, self.day, self._goal_history))

    # ---- the cycle ----

    def _cycle(self) -> str:
        state = self.ledger.state()
        if state.start_cash is None:
            self._yesterday_left_over()
            self.ledger.append('start_of_day', cash=self.broker.total_cash(), account=self.broker.account_id())
        last = next((r.get('file', '') for r in reversed(self.ledger.records) if r.get('event') == 'settings_overlay'), '')
        if last != self.settings.overlay:           # the regime overlay in use: a line when it changes
            self.ledger.append('settings_overlay', file=self.settings.overlay)
        if self.base_settings.peak_overlays:        # the peak layer in use (peak_overlays): a line when it changes
            last = next((r.get('layer', '') for r in reversed(self.ledger.records) if r.get('event') == 'peak_layer'),
                        None)
            if last != self.settings.peak_layer or self._peak_error != self._last_peak_error:
                extra = {'error': self._peak_error[:300]} if self._peak_error else {}
                self.ledger.append('peak_layer', layer=self.settings.peak_layer,
                                   hour_of_week=risk.hour_of_week(self.now), **extra)
                self._last_peak_error = self._peak_error
        plan = self._regression(self._todays_plan())
        agent_cfg = getattr(self, 'agent_cfg', None)
        if agent_cfg is not None and agent_cfg.get('own_trades'):   # an ai_trader core: only its agent's trade plan
            from oca_cores import agent as core_agent
            plan = core_agent.plan_rows(str(self.paths.data_dir), self.day.isoformat(), agent_cfg, plan)
        rows = {r['Product']: r for r in plan}
        weekend = self.day.weekday() >= 5
        state = self.ledger.state()
        watch = [p for p, r in rows.items()
                 if (not planner.eligible(r, self.settings, weekend)
                     or (self.settings.ai_no_rules and self._ai_policy_row(r)))
                 and (p not in state.products_traded() or self._reprice_due(p, r, state) or self._ai_policy_row(r))
                 and self._peak_ok(r)]
        watch += [p for p in list(state.held()) + [o['product'] for o in state.open_orders()] if p not in watch]
        bars = self._bars(watch)
        self._cycle_bars = bars
        self._cycle_regime = (entry_gates.bear_regime(getattr(self, 'regime_file', None))
                              if self.settings.regime_gate != 'off' else None)
        self._sim_hist = None                   # similar.py history: loaded at the first entry decision of the cycle
        self._agent_drops = None                # oca_cores.agent drops: read at the first entry decision of the cycle
        self.broker.update(bars)
        prices = {}
        for p, df in bars.items():
            reads = strategy.reads(df)
            if p in rows:
                rows[p].update(reads)
                rows[p]['Market_Character'] = entry_gates.market_character(df)   # bot / panic / fomo / normal
            if reads.get('Intraday_Last'):
                prices[p] = reads['Intraday_Last']
        self._sync()
        state = self.ledger.state()
        positions = self.broker.positions() if state.held() else None
        trip = risk.auto_trip_reason(state, self.settings, prices, positions)
        if trip and not self.kill.tripped():
            self.trip(trip)
        c = human.load_controls(self.paths.mode_dir(self.mode), str(self.day))   # human.py
        if c is None:                        # a torn file: the day's last good controls stay
            c = next((r['controls'] for r in reversed(self.ledger.records) if r['event'] == 'human_controls'),
                     {'pause': None, 'coins': {}})
        self._controls = c
        self._record_controls()
        self._human_commands(rows, prices)
        self._manage_exits(rows, prices)
        self._news_exits()
        entered = []
        if getattr(self, 'policy_mode', False):     # a policy core: the newest plan replaces the earlier one, so a working
            sp = self.ledger.state()                # buy of a coin the newest plan no longer names is cancelled (none filled)
            named = {r.get('Product') for r in plan}
            for o in sp.open_orders(purpose='entry'):
                if o['product'] in named or (o.get('filled_qty') or 0) != 0 or o['product'] in sp.held():
                    continue
                if self.settings.ai_order_keep_min > 0:   # ai_order_keep_min (12/08): a working buy lives that long
                    cid, placed = o.get('client_order_id'), ''   # before a plan that leaves it out cancels it
                    for r in self.ledger.records:
                        if r.get('event') == 'placed' and isinstance(r.get('intent'), dict) \
                                and r['intent'].get('client_order_id') == cid:
                            placed = r.get('time', '')
                    if placed and placed > (self.now - datetime.timedelta(
                            minutes=self.settings.ai_order_keep_min)).isoformat(timespec='seconds'):
                        continue
                self._cancel(o, "not in the AI's newest plan")
        if self.kill.tripped():
            note = f"kill switch: {self.kill.reason()}"
        elif not plan:
            note = 'no plan for today'
        elif risk.in_window(self.now, self.settings.entry_start, self.settings.entry_end):
            self._repriced = set()
            for o in self.ledger.state().open_orders(purpose='entry'):
                r = rows.get(o['product'])
                if not self._peak_ok(r or self._levels(o['product'], rows)):
                    self._cancel(o, 'peak hours ended')
            # an ai_trader plan that moved its buy (owner 11/25: "yes", a newer plan reprices the working order): when
            # the coin's first entry chunk (leg b1) is unfilled and its limit is off the row's buy by more than 0.1%,
            # every open entry chunk of the coin is cancelled (none may have filled), and _enter places the entry again
            # at the new buy this cycle (new client order ids, r<n>). Only b1 is compared: a split entry's lower chunks
            # have their own planned prices (oca_prod f6aedfe)
            s5 = self.ledger.state()
            new_buy = {}
            for o in s5.open_orders(purpose='entry'):
                r = rows.get(o['product'])
                if o.get('leg') != 'b1' or not r or r.get('Model') != 'ai_trader' or (o.get('filled_qty') or 0) != 0:
                    continue
                nb, lim = num(r.get('Buy_Start')), o.get('limit_price') or 0
                # a policy core keeps its working buy when the newer plan's price is within 0.5% (no cancel-and-replace)
                tol = 0.005 if getattr(self, 'policy_mode', False) else 0.001
                if nb and nb > 0 and lim > 0 and abs(lim - nb) / nb > tol:
                    new_buy[o['product']] = nb
            for p in sorted(new_buy):
                if any((o.get('filled_qty') or 0) != 0 for o in s5.open_orders(p, 'entry')) or p in s5.held():
                    continue
                for o in s5.open_orders(p, 'entry'):
                    self._cancel(o, 'the AI plan moved the buy to %r' % new_buy[p])
                self._repriced.add(p)
            gp = self.goal_plan(self.ledger.state(), prices)
            crash = self._btc_crash()
            if self._controls['pause']:
                note = f"human: entries paused ({self._controls['pause']})"
            elif crash:                         # btc_crash_cancel act: no buy works into a BTC crash
                for o in self.ledger.state().open_orders(purpose='entry'):
                    self._cancel(o, crash)
                note = crash
            elif gp and gp.stop:
                if gp.cancels_working:          # the overtrading guard keeps the buys it counted
                    for o in self.ledger.state().open_orders(purpose='entry'):
                        self._cancel(o, f"AGBRF: {gp.stop}")
                note = f"AGBRF: {gp.stop}"
            else:
                entered = self._enter(plan, prices, weekend)
                note = 'entered ' + ', '.join(entered) if entered else 'no new entries'
        else:
            for o in self.ledger.state().open_orders(purpose='entry'):
                self._cancel(o, 'entry window closed')
            note = 'outside the entry window'
        self.ledger.append('cycle_ok')
        state = self.ledger.state()
        return (f"{note}; holding {len(state.held())}, open orders {len(state.open_orders())}, "
                f"day P&L {state.day_pnl(prices):.2f} (fees {state.fees():.2f})")

    # ---- the CIP regression corrections, only when the owner turned them on (oca_regression/human.py) ----

    def _regression(self, plan: list) -> list:
        from oca_regression import apply as reg_apply, human as reg_human
        fit, source = reg_human.cip_corrections(self.paths.data_dir, self.now)
        last = next((r['source'] for r in reversed(self.ledger.records) if r['event'] == 'regression'), None)
        cur = source or 'not applied (turned off)'
        if (last is not None or source) and cur != last:     # a line when what is applied changes
            self.ledger.append('regression', source=cur)
        if not fit:
            return plan
        return [reg_apply.apply_row(fit, r) for r in plan]

    # ---- human controls (human.py) ----

    def _record_controls(self) -> None:
        """A 'human_controls' line when today's controls change (the first one only when there are some)."""
        last = next((r['controls'] for r in reversed(self.ledger.records) if r['event'] == 'human_controls'), None)
        c = self._controls
        if (last is None and (c['pause'] or c['coins'])) or (last is not None and last != c):
            self.ledger.append('human_controls', controls=c)

    def _human_commands(self, rows: dict, prices: dict) -> None:
        done = {r['id'] for r in self.ledger.records if r['event'] == 'human' and r.get('result') != 'waiting'}
        for hid, doc in human.commands(self.paths.mode_dir(self.mode)):
            if hid in done:
                continue
            why = human.command_problem(doc, self.now)
            d = doc or {}
            try:
                result = why or self._do_human(d, rows, prices)
            except BrokerError as error:        # recorded, then the cycle's own error path
                self.ledger.append('human', id=hid, action=d.get('action'), coin=d.get('coin'),
                                   reason=d.get('reason', ''), result='broker error %s' % (error.code or error))
                raise
            self.ledger.append('human', id=hid, action=d.get('action'), coin=d.get('coin'), reason=d.get('reason', ''),
                               result=result)

    def _sell_at_market(self, coin: str, reason: str) -> str:
        """Cancel the coin's working orders (with `reason`), then a market sell of what the trader holds (a flatten
        order): 'sold N', 'waiting' (a cancel still pending: the next cycle sells), 'selling' or 'nothing held'."""
        state = self.ledger.state()
        for o in state.open_orders(coin):
            if o['purpose'] != 'flatten':
                self._cancel(o, reason)
        self._sync()
        state = self.ledger.state()
        if [o for o in state.open_orders(coin) if o['purpose'] != 'flatten']:
            return 'waiting'
        h = state.held().get(coin)
        if not h:
            return 'nothing held'
        if state.open_orders(coin, 'flatten'):
            return 'selling'
        version = 1 + sum(1 for o in state.orders.values() if o['product'] == coin and o['purpose'] == 'flatten')
        self._place(planner.flatten_intent(coin, h.qty, self.day, version))
        return 'sold %.8g' % h.qty

    def _news_exits(self) -> None:
        """news_exit (the 12/23 simulator night): a held coin named by a bearish weight 3 hack / delisting /
        insolvency headline of breaking.json is sold at the market (act) or noted (record): one news_exit line per
        coin and headline; act tries again each cycle until the coin is sold."""
        if self.settings.news_exit == 'off':
            return
        held = self.ledger.state().held()
        for p, it in entry_gates.news_exits(getattr(self, 'news_file', None), held):
            iid = str(it.get('id') or '')
            done = [r for r in self.ledger.records if r.get('event') == 'news_exit' and r.get('product') == p
                    and r.get('item') == iid]
            if done and (self.settings.news_exit == 'record' or done[-1].get('result', '').startswith(('sold', 'selling'))
                         or p not in self.ledger.state().held()):
                continue
            title, source = str(it.get('title') or ''), str(it.get('source') or '')
            result = 'recorded' if self.settings.news_exit == 'record' else \
                self._sell_at_market(p, 'breaking news: %s' % title)
            self.ledger.append('news_exit', product=p, item=iid, mode=self.settings.news_exit, title=title,
                               source=source, result=result)
            log.warning('news exit %s (%s): %s', p, result, title)

    def _btc_crash(self) -> str:
        """btc_crash_cancel (the 12/23 simulator night): the reason when BTC is btc_crash_pct or more under its high of
        the last btc_crash_min minutes, else ''. record: a btc_crash line at most once per btc_crash_min, the buys go
        on; act: the reason (the cycle cancels the working buys and places none)."""
        s = self.settings
        if s.btc_crash_cancel == 'off':
            return ''
        rf = getattr(self, 'regime_file', None)
        mdir = os.path.dirname(str(rf)) if rf else ''
        now_ts = self.now.replace(tzinfo=early.ET).timestamp() if self.now.tzinfo is None else self.now.timestamp()
        ch = early.btc_crash(mdir, now_ts, s.btc_crash_min)
        if not (ch == ch and ch <= -s.btc_crash_pct / 100):
            return ''
        why = 'BTC %s from its %d minute high: alts fall with it' % (early.pct(ch), s.btc_crash_min)
        if s.btc_crash_cancel == 'act':
            return why
        since = (self.now - datetime.timedelta(minutes=s.btc_crash_min)).isoformat(timespec='seconds')
        if not any(r.get('event') == 'btc_crash' and r.get('time', '') > since for r in self.ledger.records):
            self.ledger.append('btc_crash', mode='record', reason=why, btc_change=ch)
        return ''

    def _do_human(self, d: dict, rows: dict, prices: dict) -> str:
        action, coin = d['action'], str(d.get('coin', ''))
        state = self.ledger.state()
        if action == 'cancel_buys':
            buys = [o for o in state.open_orders(purpose='entry') if coin == '*' or o['product'] == coin]
            for o in buys:
                self._cancel(o, 'human: cancel buys')
            return 'cancelled %d' % len(buys)
        if action == 'cancel_order':
            o = state.orders.get(str(d.get('order', '')))
            if not o or o['status'] not in ('PLACED', 'PENDING', 'OPEN', 'QUEUED') or o['purpose'] != 'entry':
                return 'no such working buy'
            self._cancel(o, 'human: cancel order')
            return 'cancelled'
        if action == 'sell_now':
            return self._sell_at_market(coin, 'human: sell now')
        # raise_stop
        price = human._f(d.get('price'))
        h = state.held().get(coin)
        if not h:
            return 'nothing held'
        if price is None:
            return 'no price'
        cur = state.stops.get(coin)
        if cur is not None and price <= cur:
            return 'not over the stop %s' % cur
        last = prices.get(coin)
        if last is not None and price >= last:
            return 'not under the last price %s' % last
        self.ledger.append('stop_moved', product=coin, stop_price=price, reason='human')
        for o in state.open_orders(coin, 'exit'):
            self._cancel(o, 'human: stop raised')
        self._sync()
        if not self.ledger.state().open_orders(coin, 'exit'):
            self._place_exits(coin, self._levels(coin, rows))
        return 'stop %s' % price

    def _yesterday_left_over(self) -> None:
        """Each day has its own ledger, so what yesterday's flatten left (coins, working orders: it failed both at
        23:55 and on the retries) would be unknown to today's. Flatten it on yesterday's ledger (its record stays
        with that day); if something is still left, trip the kill switch so a person looks at the account."""
        prev = self.day - datetime.timedelta(days=1)
        path = self.paths.ledger_file(self.mode, prev)
        if not path.exists():
            return
        old = Ledger(path, clock=self.clock)
        st = old.state()
        left = sorted(set(st.held()) | {o['product'] for o in st.open_orders()})
        if not left:
            return
        log.warning("left over from %s: %s; flattening it", prev, ', '.join(left))
        today, day = self.ledger, self.day
        self.ledger, self.day = old, prev
        try:
            result = self.flatten(f"left over from {prev}")
        finally:
            self.ledger, self.day = today, day
        st = old.state()
        still = sorted(set(st.held()) | {o['product'] for o in st.open_orders()})
        self.ledger.append('left_over', day=str(prev), products=left, result=result, still=still)
        if still:
            self.trip(f"{prev} positions or orders still open after the flatten: {', '.join(still)}")

    def _similar_check(self, product, row) -> str:
        """similar.py: how similar past setups ended; one similar_setups ledger line per coin and day; the refusal
        reason when similar_gate is block and similar_min_n or more of them lost on average."""
        rfile = getattr(self, 'regime_file', None)
        if self._sim_hist is None:
            mdir = self.paths.mode_dir(self.mode)
            hist_file = str(Path(rfile).parent / 'regime_history.jsonl') if rfile else None
            learning = self.paths.data_dir / 'screeners' / 'cip' / 'validation' / 'learning.jsonl'
            self._sim_hist = similar.history(mdir, self.day.isoformat(), learning, hist_file)
            self._sim_state = entry_gates.regime_state(rfile)
            self._sim_fear_greed = entry_gates.regime_fear_greed(rfile)
        f = similar.features(row, self._sim_state or None, self.now.hour)
        out = similar.summarize(f, self._sim_hist)
        if not any(r.get('event') == 'similar_setups' and r.get('product') == product for r in self.ledger.records):
            nf = entry_gates.breaking_news(getattr(self, 'news_file', None), product)
            news = (1 if nf['market_wide'] else 2) if nf else 0
            ch = row.get('Market_Character')
            self.ledger.append('similar_setups', product=product, n=out['n'], wins=out['wins'],
                               avg_net_pct=out['avg_net_pct'],
                               conditions=similar.conditions(self._sim_state or '', self._sim_fear_greed,
                                                             ch if isinstance(ch, str) else '', news, out))
        if (self.settings.similar_gate == 'block' and out['n'] >= self.settings.similar_min_n
                and out['avg_net_pct'] is not None and out['avg_net_pct'] < 0):
            return 'similar setups lost: %d of them, %d won, average %.2f%%' % (out['n'], out['wins'],
                                                                              100 * out['avg_net_pct'])
        return ''

    def _peak_ok(self, row: dict | None) -> bool:
        """Inside the coin's peak hours (always true when the setting is off)."""
        if not self.settings.require_peak_window:
            return True
        if not row:
            return False
        if row.get('Model') == 'ai_trader':            # an AI plan row: the agent picked its time
            return True
        return bool(risk.in_peak_window(self.now, row.get('Peak_Start_How'), row.get('Peak_End_How'),
                                        self.settings.peak_window_pad_hours))

    def _todays_plan(self) -> list[dict]:
        """The plan rows, or [] when the file is not for today's trading day (a stale plan never trades)."""
        rows = read_plan(self.plan_file)
        if not rows:
            return []
        day = str(rows[0].get('Trading_Day', ''))[:10]
        if day != str(self.day):
            log.warning("Plan %s is for %s, not today %s: no new entries", self.plan_file, day, self.day)
            return []
        return rows

    def _bars(self, products: list) -> dict:
        """Recent 5 minute bars of the coins we may trade or hold."""
        out = {}
        if self.bars_loader is None:
            return out
        for p in products:
            try:
                df = self.bars_loader(p)
            except Exception as error:
                log.warning("%s: no fresh bars (%s)", p, error)
                continue
            if df is not None and len(df):
                out[p] = df
        return out

    def _sync(self) -> None:
        """Record status changes and fills of our open orders."""
        for o in self.ledger.state().open_orders():
            d = self.broker.order(o['client_order_id'], o.get('order_id'))
            if not d:
                continue
            if d.get('status') != o['status'] or (d.get('filled_qty') or 0) != (o.get('filled_qty') or 0):
                self.ledger.append('status', client_order_id=o['client_order_id'], product=o['product'], **d)
                if d.get('status') == 'FILLED':
                    log.info("Filled %s %s %s %.8g at %s", o['product'], o['leg'], o['side'],
                             d.get('filled_qty') or 0, d.get('filled_price'))

    def _manage_exits(self, rows: dict, prices: dict) -> None:
        """Bracket exits for everything held: placed after fills; when the 5 minute trend weakens, all
        moved to Target 1; the stop raised to break-even (cost + fees) once the first target (split) or
        Target 2 (ladder) is hit. A change cancels the exits and places new ones in the same cycle
        (Coinbase can't edit a bracket order)."""
        s = self.settings
        state = self.ledger.state()
        for product, h in state.held().items():
            levels = self._levels(product, rows)
            live = {**levels, **{k: v for k, v in rows.get(product, {}).items() if k in READ_KEYS}}
            mode = state.exit_modes.get(product)
            if mode is None:
                mode = strategy.exit_mode(live, s.split_min_reward_risk, s.ladder_min_reward_risk)
                self.ledger.append('exit_mode', product=product, mode=mode, reads=_reads(live))
            open_exits = state.open_orders(product, 'exit')
            covered = sum(o['base_size'] - (o.get('filled_qty') or 0) for o in open_exits)
            if not open_exits:
                self._place_exits(product, levels)
                continue
            reprice = ''
            if abs(covered - h.qty) > 1e-6 * h.qty:
                reprice = f"resize exits to {h.qty:.8g}"
            policy = getattr(self, 'policy_mode', False)        # a policy core: the agent's own exits
            if not policy and mode != strategy.TARGET1 and strategy.weakened(live) and num(levels.get('Sell_Target_1')):
                self.ledger.append('exit_mode', product=product, mode=strategy.TARGET1, reads=_reads(live),
                                   note='5 minute trend turned bearish: everything to Target 1', downgraded=True)
                reprice = reprice or 'trend weakened: everything to Target 1'
            hit_leg = {strategy.SPLIT: 'x1', strategy.LADDER: 'x2'}.get(_first_exit_mode(self.ledger.records, product))
            if not policy and hit_leg and _target_filled(state, product, hit_leg):
                even = self.broker.round_price(product, h.avg_cost * (1 + self.round_trip_fee / 100), 'stop')
                last = prices.get(product)
                if (last is None or last > even) and any((o.get('stop_price') or 0) < even * (1 - 1e-9)
                                                         for o in open_exits):
                    self.ledger.append('stop_moved', product=product, stop_price=even,
                                       reason='break-even after the first target')   # the rest can't turn into a loss
                    reprice = reprice or 'stop to break-even'
            if reprice:
                for o in open_exits:
                    self._cancel(o, reprice)
                self._sync()
                if not self.ledger.state().open_orders(product, 'exit'):
                    self._place_exits(product, levels)

    def _place_exits(self, product: str, levels: dict) -> None:
        """The bracket exits for everything held in a coin, at the current exit mode and stop."""
        state = self.ledger.state()
        h = state.held().get(product)
        if h is None:
            return
        version = state.exit_versions.get(product, 0) + 1
        stop = state.stops.get(product) or num(levels.get('Stop_Exit'))
        mode = state.exit_modes.get(product) or strategy.TARGET1
        t1 = num(levels.get('Sell_Target_1')) or 0
        hit = [int(o['leg'][1:]) for o in state.orders.values() if o['product'] == product and o['purpose'] == 'exit'
               and _target_filled(state, product, o['leg'])]
        first = 1 if mode == strategy.TARGET1 else 1 + max(hit, default=0)
        # max_target1_pct (11/30): the targets no further than that over the average cost (a day's reach in this
        # market), never under the fee round trip + min_target_net_pct; a policy core keeps the agent's own exits
        day_cap = None
        if self.settings.max_target1_pct > 0 and not getattr(self, 'policy_mode', False) and h.avg_cost > 0:
            c = h.avg_cost * (1 + self.settings.max_target1_pct / 100)
            fee_floor = h.avg_cost * (1 + (self.round_trip_fee + self.settings.min_target_net_pct) / 100)
            day_cap = self.broker.round_price(product, c if c > fee_floor else fee_floor, 'sell')
        intents = planner.exit_intents(product, h.qty, levels, mode, self.day, version, stop_price=stop,
                                       min_order_dollars=self.settings.min_order_dollars,
                                       step=self.broker.size_step(product, t1), first=first, cap=day_cap)
        if not intents:     # every target of the plan is already sold at: the rest goes at the last one
            intents = planner.exit_intents(product, h.qty, levels, strategy.TARGET1, self.day, version,
                                           stop_price=stop, min_order_dollars=self.settings.min_order_dollars,
                                           step=self.broker.size_step(product, t1),
                                           cap=num(levels.get(f'Sell_Target_{max(hit, default=1)}')))
        for intent in intents:
            self._place(intent, version=version)

    def _reprice_count(self, product: str) -> int:
        """The coin's entries cancelled today because the AI plan moved its buy."""
        return sum(1 for r in self.ledger.records if r['event'] == 'cancel_requested' and r.get('product') == product
                   and str(r.get('reason') or '').startswith('the AI plan moved the buy')
                   and 'b1' in str(r.get('client_order_id') or ''))

    def _reprice_due(self, product: str, row: dict, state) -> bool:
        """An AI plan row's entry waits to be placed again: every entry order of the coin today was cancelled because
        the plan moved its buy (placed == such cancels), none is open and none is held (oca_prod trader.h)."""
        if row.get('Model') != 'ai_trader':
            return False
        if state.open_orders(product, 'entry') or product in state.held():
            return False
        placed = sum(1 for r in self.ledger.records if r['event'] == 'placed' and isinstance(r.get('intent'), dict)
                     and r['intent'].get('product') == product and r['intent'].get('purpose') == 'entry'
                     and r['intent'].get('leg') == 'b1')
        return placed > 0 and placed == self._reprice_count(product)

    def _enter(self, plan: list[dict], prices: dict, weekend: bool) -> list[str]:
        entered = []
        refused = {r['product']: r['reason'] for r in self.ledger.records if r['event'] == 'refused'}
        rejected = {r.get('product') for r in self.ledger.records if r['event'] == 'rejected'}
        manual = self.manual.products_in_use()
        for row in plan:
            product = row['Product']
            state = self.ledger.state()
            again = self._reprice_due(product, row, state)
            repriced = getattr(self, '_repriced', set())
            if again:
                repriced.add(product)
            reentry = product in state.products_traded() and not again and self._ai_reentry_ok(product, row, state)
            if (product in state.products_traded() and not again and not reentry) or product in rejected:
                continue
            ai = self._ai_policy_row(row)
            # ai_no_rules (owner 12/08: "The AI cores should have not rules, restrictions, or limits"): the AI's own plan
            # rows skip the preset filters and gates; only its own policy caps, the cash, a real price and the human
            # controls apply
            free_ai = self.settings.ai_no_rules and ai
            if free_ai:
                reason = '' if strategy.buy_levels(row, strategy.FULL) else 'no buy / stop levels'
            else:
                reason = planner.eligible(row, self.settings, weekend)
            if not reason and ai:               # the agent's own daily caps
                cap = self.policy_cap('max_daily_loss', 0)
                if cap > 0 and state.day_pnl(prices) <= -cap:
                    reason = "the agent's daily loss cap %.2f reached" % cap
                tc = int(self.policy_cap('max_trades_per_day', 0))
                if not reason and tc > 0 and self._trades_today() >= tc:
                    reason = "the agent's cap of %d trades a day reached" % tc
            if not reason and product in manual:
                reason = 'manual trade in this coin'
            hc = self._controls['coins'].get(product)
            if not reason and hc and hc['block']:
                reason = f"human: blocked ({hc['block']})"
            if not reason and self.settings.require_peak_window and row.get('Model') != 'ai_trader':   # an AI plan row: its own time
                inside = risk.in_peak_window(self.now, row.get('Peak_Start_How'), row.get('Peak_End_How'),
                                             self.settings.peak_window_pad_hours)
                reason = 'no peak window in the plan' if inside is None else '' if inside else 'outside its peak hours'
            if not reason and product not in prices:
                reason = 'no live price'
            mode = strategy.entry_mode(row) if not reason else None
            if mode and ai:                     # a policy core: one buy at the AI's own price
                mode = strategy.FULL
            if mode == strategy.SCALE_IN and self.settings.single_entry:   # single_entry (12/08): one buy, no averaging down
                mode = strategy.FULL
            if mode == strategy.BOTTOM and not strategy.bottom_confirmed(row) and not ai:
                reason = 'strong downtrend: waiting for a bottom at the add price'
            intents = []
            settings = self.settings
            if not reason:
                gp = self.goal_plan(state, prices)
                if gp and gp.stop:
                    break                       # e.g. the last entry of the day was just placed
                if gp:                          # AGBRF sets the risk, under the hard max_risk_per_trade
                    settings = dataclasses.replace(settings, max_risk_per_trade=gp.risk_per_trade)
                if ai:                          # the agent's own size (its plan's dollars, else its caps), within the cash
                    dl = num(row.get('AI_Dollars'))
                    if dl and dl > 0:
                        settings = dataclasses.replace(settings, max_position_dollars=min(dl, settings.max_position_dollars),
                                                       max_risk_per_trade=1e15)
                    room = self.broker.cash() / (1 + self.settings.taker_fee_pct / 100) - 0.01
                    if settings.max_position_dollars > room:
                        settings = dataclasses.replace(settings, max_position_dollars=room if room > 0 else 0)
                reason = self.broker.product_problem(product)     # live: trading disabled, limit only ...
                if not reason:
                    step = self.broker.size_step(product, num(row.get('Buy_Start')))
                    intents = planner.entry_intents(row, mode, settings, self.day, self.round_trip_fee, step=step)
                    if reentry:                 # a policy core's new entry in a coin it traded today: its own ids
                        n = self._entries_today(product)
                        intents = [dataclasses.replace(i, client_order_id=i.client_order_id + 'e%d' % n) for i in intents]
                    if product in repriced:     # a repriced AI entry: its own client order ids (r1, r2, ...)
                        n = self._reprice_count(product)
                        intents = [dataclasses.replace(i, client_order_id=i.client_order_id + 'r%d' % n) for i in intents]
                    if hc and hc['size_factor'] < 1.0:      # human: smaller entries in this coin
                        intents = [dataclasses.replace(i, base_size=planner.round_down(i.base_size * hc['size_factor'], step))
                                   for i in intents]
                        intents = [i for i in intents if i.base_size > 0]
                    rr = self._reward_risk_check(intents, row) \
                        if self.settings.min_net_reward_risk > 0 and not free_ai and intents else ''
                    rs = risk.check_entry(intents, row, state, settings, self.broker.cash(), prices,
                                          self.settings.taker_fee_pct,    # a marketable buy is a taker
                                          reentry=product in repriced or reentry)
                    if free_ai:                 # the AI's own trade: only its caps, the cash and a size that rounds
                        rs = [x for x in rs if 'orders today' not in x and '% above the last price' not in x
                              and 'at or under the stop' not in x and 'already traded today' not in x]
                    reason = '; '.join(([rr] if rr else []) + rs)
            # similar setups first, so every setup that reaches the gates is looked up and recorded (owner 11/23)
            if not reason and not free_ai and self.settings.similar_gate != 'off':
                reason = self._similar_check(product, row)
            if not reason and not free_ai and self.settings.news_gate != 'off':
                nf = entry_gates.breaking_news(getattr(self, 'news_file', None), product)
                if nf and self.settings.news_gate == 'block':
                    reason = nf['reason']
                elif nf:                        # record only: the entry goes ahead, the flag is measured
                    self.ledger.append('gate_flag', product=product, gate='news', mode=mode, reason=nf['reason'],
                                       news_time=nf['time'], market_wide=nf['market_wide'])
            if not reason and self.settings.max_losses_per_day > 0:     # session limit: N losing trades, done
                losses = sum(1 for h in state.holdings.values() if h.bought > 0 and h.qty == 0 and h.realized < 0)
                if losses >= self.settings.max_losses_per_day:
                    reason = '%d losing trades today: no new entries (max_losses_per_day %d)' % (
                        losses, self.settings.max_losses_per_day)
            if not reason and not free_ai and self.settings.downtrend_gate != 'off':
                flag = entry_gates.downtrend(getattr(self, '_cycle_bars', {}).get(product))
                if flag and self.settings.downtrend_gate == 'block':
                    reason = flag['reason']
                elif flag:                      # record only: the entry goes ahead, the flag is measured
                    self.ledger.append('gate_flag', product=product, gate='downtrend', mode=mode, **flag)
            rg = getattr(self, '_cycle_regime', None)
            if not reason and not free_ai and self.settings.regime_gate != 'off' and rg:
                if self.settings.regime_gate == 'block':
                    reason = rg['reason']
                else:                           # record only: the entry goes ahead, the flag is measured
                    self.ledger.append('gate_flag', product=product, gate='regime', mode=mode, reason=rg['reason'],
                                       state=rg['state'], drawdown_pct=rg['drawdown_pct'])
            if not reason and not free_ai:     # early_signals.py (12/08 study)
                reason = self._early_check(product, row, mode)
            if not reason and not free_ai and getattr(self, 'agent_reads', False):    # the AI agent core: a coin its review dropped
                if self._agent_drops is None:
                    from oca_cores import agent as core_agent
                    self._agent_drops = core_agent.decision_drops(str(self.paths.data_dir), self.day.isoformat(),
                                                                  time.time())
                if product in self._agent_drops:
                    reason = 'dropped by the AI review: ' + self._agent_drops[product]
            if reason:
                if refused.get(product) != reason:
                    self.ledger.append('refused', product=product, reason=reason)
                    refused[product] = reason
                continue
            if self.kill.tripped():             # checked again right before placing
                break
            levels = {k: row.get(k) for k in LEVEL_KEYS + ('Peak_Start_How', 'Peak_End_How')}
            if ai:                              # a policy core: the plan it came from and the agent's size (re-entry)
                self.ledger.append('entry_mode', product=product, mode=mode, reads=_reads(row), levels=levels,
                                   risk_per_trade=settings.max_risk_per_trade,
                                   position_dollars=settings.max_position_dollars,
                                   ai_plan=row.get('AI_Plan') if row.get('AI_Plan') is not None else '')
            else:
                self.ledger.append('entry_mode', product=product, mode=mode, reads=_reads(row), levels=levels,
                                   risk_per_trade=settings.max_risk_per_trade)
            try:
                for intent in intents:
                    self._place(intent)
            except BrokerError as error:
                if getattr(error, 'error_class', '') != 'reject':
                    raise                       # rate / infra / auth: the cycle's error path and the kill switch
                # a broker reject of this order (too large for the coin's volume, price protection, product
                # status ...) is permanent for the coin today: recorded and refused, never retried every cycle
                # (11/19 replay: one ORDER_TOO_LARGE retried 5 cycles tripped the kill switch for the whole day)
                reason = 'broker rejected the entry: %s' % (error.code or error)
                self.ledger.append('rejected', product=product, code=error.code, message=str(error)[:300])
                self.ledger.append('refused', product=product, reason=reason)
                refused[product] = reason
                log.warning("%s: %s", product, error)
                continue
            entered.append(f"{product} ({mode}, {sum(i.base_size for i in intents):.8g})")
        return entered

    def _reward_risk_check(self, intents, row) -> str:
        """min_net_reward_risk (12/08): Target 1's net gain after the fee round trip, under the max_target1_pct cap the
        exits use, must be at least min_net_reward_risk times the stop's net loss; else why the entry is refused."""
        q = sum(i.base_size for i in intents)
        if q <= 0:
            return ''
        avg = sum(i.base_size * (i.limit_price or 0) for i in intents) / q
        stop, t1 = num(row.get('Stop_Exit')), num(row.get('Sell_Target_1'))
        if not stop or not t1 or avg <= 0:
            return 'no Target 1 or stop to weigh'
        tgt = t1
        if self.settings.max_target1_pct > 0:
            tgt = min(tgt, avg * (1 + self.settings.max_target1_pct / 100))
        reward = 100 * (tgt / avg - 1) - self.round_trip_fee
        risk_ = 100 * (1 - stop / avg) + self.round_trip_fee
        if risk_ <= 0 or reward >= self.settings.min_net_reward_risk * risk_:
            return ''
        return "Target 1 nets %.2f%%, under %.6g x the stop's %.2f%% net loss" % (
            reward, self.settings.min_net_reward_risk, risk_)

    def _early_check(self, product: str, row: dict, mode) -> str:
        """The chase, order flow, BTC and unlock gates for a long entry (early_signals.py); '' = go. In record mode
        each tripped gate writes a gate_flag line and the entry goes ahead."""
        s = self.settings
        rf = getattr(self, 'regime_file', None)
        mdir = os.path.dirname(str(rf)) if rf else ''
        out = ''
        now_ts = self.now.replace(tzinfo=early.ET).timestamp() if self.now.tzinfo is None else self.now.timestamp()

        def gate(gmode, name, why, extra):
            nonlocal out
            if not why or out:
                return
            if gmode == 'block':
                out = why
                return
            self.ledger.append('gate_flag', product=product, gate=name, mode=mode, reason=why, **extra)
        fl = early.flow(mdir, product, now_ts, s.flow_window_min) \
            if (s.flow_gate != 'off' or s.chase_gate != 'off') and mdir else early.Flow()

        def flow_obj():
            return {'prints': fl.prints, 'books': fl.books,
                    'buy_share': fl.buy_share if fl.buy_share == fl.buy_share else None,
                    'book_ratio': fl.book_ratio if fl.book_ratio == fl.book_ratio else None}
        if s.chase_gate != 'off':
            why = ''
            ch = num(row.get('Change_24h'))
            if ch is not None and ch >= s.chase_max_change_24h:
                why = 'chasing: up %s in 24h (chase_max_change_24h %s)' % (early.pct(ch), early.pct(s.chase_max_change_24h))
            if not why:
                vx = early.last_hour_volume_x(getattr(self, '_cycle_bars', {}).get(product))
                buyers = fl.buy_share == fl.buy_share and fl.buy_share >= s.flow_min_buy_share
                if vx == vx and vx >= s.chase_volume_x and not buyers:
                    why = 'chasing: last hour at %.1fx volume without buyers in charge' % vx
            x = flow_obj()
            if ch is not None:
                x['change_24h'] = ch
            gate(s.chase_gate, 'chase', why, x)
        if s.flow_gate != 'off':
            why = ''
            if not fl.prints or not fl.books:
                why = 'no order flow read in the last %d minutes' % s.flow_window_min
            elif fl.buy_share < s.flow_min_buy_share:
                why = 'order flow: buys %.0f%% of prints (flow_min_buy_share %.0f%%)' % (
                    100 * fl.buy_share, 100 * s.flow_min_buy_share)
            elif fl.book_ratio < s.flow_min_book_ratio:
                why = 'order flow: book bid/ask depth %.2f (flow_min_book_ratio %.2f)' % (fl.book_ratio,
                                                                                          s.flow_min_book_ratio)
            gate(s.flow_gate, 'flow', why, flow_obj())
        if s.btc_gate != 'off':
            why = ''
            b4 = early.btc_change_4h(mdir, now_ts)
            if b4 == b4 and b4 <= -s.btc_drop_4h_pct / 100:
                why = 'BTC %s in 4 hours: alts fall with it' % early.pct(b4)
            elif early.in_et_window(now_ts, s.no_long_start, s.no_long_end):
                why = 'no new longs %s to %s ET' % (s.no_long_start, s.no_long_end)
            gate(s.btc_gate, 'btc', why, {'btc_4h': b4 if b4 == b4 else None})
        if s.unlock_gate != 'off':
            # the core's own etc/oca_unlocks.json, else the main data root's (the regime file's $OCA_DATA/var/oca_market/..)
            uf = os.path.join(str(self.paths.data_dir), 'etc', 'oca_unlocks.json')
            if not os.path.exists(uf) and mdir:
                uf = os.path.join(os.path.dirname(os.path.dirname(mdir)), 'etc', 'oca_unlocks.json')
            gate(s.unlock_gate, 'unlock', early.unlock_near(uf, product, now_ts, s.unlock_days_before), {})
        return out

    # ---- broker calls, each recorded in the ledger ----

    def _place(self, intent, version: int = 1) -> None:
        intent = self.broker.normalize(intent)          # live: Coinbase's size and price increments
        res = self.broker.place(intent.record())
        self.ledger.append('placed', intent=intent.record(), order_id=(res or {}).get('order_id'), version=version)
        log.info("Placed %s %s %s %s %.8g %s %s", intent.product, intent.leg, intent.side, intent.order_type,
                 intent.base_size, intent.limit_price or '', intent.stop_price or '')
        self._sync()

    def _cancel(self, order: dict, reason: str) -> None:
        self.broker.cancel(order['client_order_id'], order.get('order_id'))
        self.ledger.append('cancel_requested', client_order_id=order['client_order_id'], product=order['product'],
                           reason=reason)
        d = self.broker.order(order['client_order_id'], order.get('order_id'))   # record an immediate cancel
        if d and d.get('status') != order['status']:
            self.ledger.append('status', client_order_id=order['client_order_id'], product=order['product'], **d)

    def _levels(self, product: str, rows: dict) -> dict:
        """The plan levels recorded when the position was entered (else today's row)."""
        for r in reversed(self.ledger.records):
            if r['event'] == 'entry_mode' and r['product'] == product and r.get('levels'):
                return dict(r['levels'])
        return {k: rows.get(product, {}).get(k) for k in LEVEL_KEYS + ('Peak_Start_How', 'Peak_End_How')}

    def _broker_error(self, error: BrokerError) -> str:
        self.ledger.append('error', message=str(error), status=error.status, code=error.code)
        log.error("Broker error: %s", error)
        state = self.ledger.state()
        if self.kill.tripped():
            pass
        elif error.auth_failure:
            self.trip(f"authentication failed: {error}")
        elif state.error_streak >= self.settings.max_api_errors:
            self.trip(f"{state.error_streak} broker errors in a row")
        return f"broker error: {error}"


def _target_filled(state, product: str, leg: str) -> bool:
    """A bracket leg sold at its target (not its stop)."""
    return any(o['product'] == product and o['leg'] == leg and o['status'] == 'FILLED'
               and (o.get('filled_price') or 0) >= (o.get('limit_price') or 0) * (1 - 1e-9)
               for o in state.orders.values())


def _first_exit_mode(records: list, product: str) -> str | None:
    """The exit mode chosen when the position was opened (before any downgrade)."""
    return next((r['mode'] for r in records if r['event'] == 'exit_mode' and r.get('product') == product), None)


def _reads(row: dict) -> dict:
    return {k: (None if (isinstance(v, float) and v != v) else v) for k, v in row.items() if k in READ_KEYS}


def eastern_now() -> datetime.datetime:
    """Naive US Eastern time, whatever the machine's time zone. It keeps datetime's fold (1 in the second 01:00-02:00
    hour when the clocks go back), so the virtual broker can tell the two hours apart (virtual.utc_of)."""
    from zoneinfo import ZoneInfo
    return datetime.datetime.now(ZoneInfo('America/New_York')).replace(tzinfo=None)
