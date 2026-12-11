# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""open_crypto's trader tests (tests/test_trader.py), run on the virtual broker. make_trader and the broker tests use
the PAPER_COMPAT fill model (every realistic condition off), which must reproduce open_crypto's paper broker exactly;
the realistic conditions have their own tests in test_virtual.py."""

import datetime
import json

import pandas as pd

from oca_trader import agbrf, cli, planner, risk, strategy
from oca_trader.ledger import Ledger
from oca_trader.settings import TradeConfigError, TradePaths, TradeSettings, check_mode
from oca_trader.trader import Trader
from oca_trader.virtual import BrokerError, VirtualBroker

from .pytest_compat import collect, pytest

cli.load_product_facts = lambda: []      # no network in the tests

# open_crypto's paper fill rules: fill at the limit when touched, no volume cap, no spread, no fast-market rule
PAPER_COMPAT = dict(virtual_through_pct=0.0, virtual_touch_fill_prob=1.0, virtual_participation_pct=1e9,
                    virtual_fast_range_atr=1e9, virtual_max_spread_pct=1e9, virtual_spread_pct=0.0,
                    virtual_min_bar_volume_usd=0.0, virtual_gap_minutes=10 ** 6, virtual_weekend_liquidity_factor=1.0)


def TS(**kw):
    return TradeSettings(**{**PAPER_COMPAT, **kw})


DAY = datetime.date(2026, 10, 21)            # a Wednesday: hour of the week 48 + hour


class Clock:
    def __init__(self, hhmm='10:00', day=DAY):
        self.set(hhmm, day)

    def set(self, hhmm, day=None):
        h, m = (int(x) for x in hhmm.split(':'))
        self.now = datetime.datetime.combine(day or self.now.date(), datetime.time(h, m))

    def __call__(self):
        return self.now


class Bars:
    """5 minute bars at 100 from 07:00 to the clock (the last one still forming); overrides by bar start."""

    def __init__(self, clock, base=100.0):
        self.clock, self.base, self.moves = clock, base, {}
        self.calls = []

    def at(self, hhmm, o, h, l, c, day=None):  # noqa: E741
        hh, mm = (int(x) for x in hhmm.split(':'))
        self.moves[datetime.datetime.combine(day or self.clock.now.date(), datetime.time(hh, mm))] = (o, h, l, c)

    def __call__(self, product):
        self.calls.append(product)
        start = datetime.datetime.combine(self.clock.now.date(), datetime.time(7, 0))
        idx = pd.date_range(start, self.clock.now, freq='5min')
        rows = [self.moves.get(t.to_pydatetime(), (self.base, self.base + 0.1, self.base - 0.1, self.base))
                for t in idx]
        return pd.DataFrame(rows, columns=['Open', 'High', 'Low', 'Close'], index=idx.tz_localize('America/New_York'))


def plan_row(**kw):
    row = {'DT_Rank': 1, 'Trading_Day': DAY.isoformat(), 'Product': 'SOL-USD', 'Day_Trade_Score': 60,
           'Collapse_Risk': 'Low', 'Reference_Price': 100, 'Entry_Style': 'Full size', 'Buy_Start': 99,
           'Add_Price': 97, 'Stop_Exit': 94, 'Average_Entry': 98, 'Sell_Target_1': 101.5, 'Sell_Target_2': 104,
           'Sell_Target_3': 105, 'Sell_Target_4': 106, 'Reward_Risk': 1.5, 'Direction': 'Bullish',
           'Daily_Trend': 'Bullish', 'Peak_Start_How': 57, 'Peak_End_How': 61, 'Weekend': False, 'Size_Factor': 1.0,
           'Volume_Rank': 5, 'Spread_Pct': 0.05, 'Bid_Depth_2pct': 500000, 'Ask_Depth_2pct': 400000}
    row.update(kw)
    return row


def write_plan(path, rows):
    pd.DataFrame(rows).to_csv(path, index=False)


@pytest.fixture
def env(tmp_path):
    tpaths = TradePaths(tmp_path)
    tpaths.create('virtual')
    plan = tmp_path / 'plan.csv'
    write_plan(plan, [plan_row()])
    clock = Clock('10:00')
    bars = Bars(clock)
    return tpaths, plan, clock, bars


def make_trader(env, settings=None, mode='virtual', kill_env=None):
    tpaths, plan, clock, bars = env
    settings = settings or TS()
    broker = VirtualBroker(tpaths.account_file(mode), settings, clock)
    return Trader(mode, settings, tpaths, broker, plan, bars_loader=bars, clock=clock,
                  kill=risk.KillSwitch(tpaths.kill_file, kill_env or {}), sleep=lambda s: None)


# ---- settings and the mode gate ----

def test_dev_trades_virtual_only(tmp_path):
    for mode in ('paper', 'live'):
        with pytest.raises(TradeConfigError, match='virtual only'):
            check_mode(mode, {'OCA_COINBASE_LIVE': 'yes'})
    with pytest.raises(TradeConfigError, match='OCA_TRADING_DISABLED'):
        check_mode('virtual', {'OCA_TRADING_DISABLED': '1'})
    check_mode('virtual', {})
    check_mode('off', {})
    for mode in ('paper', 'live', 'dry_run'):
        with pytest.raises(SystemExit):
            cli.main(['cycle', '--mode', mode, '--data-dir', str(tmp_path)], env={'OCA_COINBASE_LIVE': 'yes'})
    assert not (tmp_path / 'trading' / 'coinbase' / 'live').exists()
    assert not (tmp_path / 'trading' / 'coinbase' / 'paper').exists()


def test_paper_cash_is_an_alias_of_virtual_cash(tmp_path):
    f = tmp_path / 's.json'
    f.write_text(json.dumps({'paper_cash': 50000}))
    assert TradeSettings.load(f).virtual_cash == 50000
    f.write_text(json.dumps({'paper_cash': 1, 'virtual_cash': 2}))
    assert TradeSettings.load(f).virtual_cash == 2


def test_settings_refuse_secrets_and_unknown_keys(tmp_path):
    f = tmp_path / 's.json'
    f.write_text(json.dumps({'api_key': 'x'}))
    with pytest.raises(TradeConfigError, match='credentials'):
        TradeSettings.load(f)
    f.write_text(json.dumps({'max_risk': 1}))
    with pytest.raises(TradeConfigError, match='unknown'):
        TradeSettings.load(f)
    f.write_text(json.dumps({'max_open_positions': 2, 'symbol_denylist': ['doge']}))
    s = TradeSettings.load(f)
    assert s.max_open_positions == 2 and s.symbol_denylist == ['DOGE-USD']


def test_an_aggressive_paper_profile_never_reaches_live(tmp_path):
    f = tmp_path / 's.json'
    f.write_text(json.dumps({'max_position_dollars': 5000, 'max_risk_per_trade': 500, 'max_open_positions': 6,
                             'max_orders_per_day': 300, 'max_daily_loss': 1000, 'min_day_trade_score': 30,
                             'max_total_exposure': 25000, 'require_peak_window': False, 'peak_window_pad_hours': 3,
                             'use_plan_size_factor': False, 'max_spread_pct': 2.0, 'goal_period': 'daily',
                             'goal_amount': 1000, 'goal_trades_per_day': 12, 'goal_max_risk_pct': 5,
                             'live_max_open_positions': 2, 'maker_fee_pct': 0.25}))
    s = TradeSettings.load(f)
    assert s.for_mode('virtual') is s and s.for_mode('paper') is s and s.max_open_positions == 6
    live = s.for_mode('live')
    base = TS()
    assert live.max_open_positions == 2                     # its own live_* limit
    assert (live.max_position_dollars, live.max_risk_per_trade, live.max_orders_per_day, live.max_daily_loss,
            live.min_day_trade_score, live.max_total_exposure) == (1700, 75, 60, 250, 45, 5000)
    assert (live.goal_period, live.goal_amount, live.goal_base_capital) == ('daily', 100, 5000)
    assert live.live_quote == 'USDC'
    assert (live.max_spread_pct, live.min_depth_usd, live.peak_window_pad_hours, live.use_plan_size_factor,
            live.require_peak_window) == (0.5, 50000, 0, True, True)    # the conservative gates
    assert agbrf.risk_cap(live, 5000) == 75                 # $75 a trade, under 2% of the $5000
    for key in ('require_peak_window', 'peak_window_pad_hours', 'use_plan_size_factor', 'max_spread_pct',
                'goal_trades_per_day', 'goal_max_risk_pct', 'goal_min_capital_pct'):
        assert getattr(live, key) == getattr(base, key), key
    assert live.maker_fee_pct == 0.25                       # fees are shared, not a risk setting
    with pytest.raises(SystemExit):           # and live is not even a choice of the DEV command line
        cli.main(['cycle', '--mode', 'live', '--data-dir', str(tmp_path), '--settings-file', str(f)])


# ---- planner and strategy ----

def test_trader_universe_gates():
    s = TS()
    assert planner.eligible(plan_row(), s) == ''
    assert 'top 100' in planner.eligible(plan_row(Volume_Rank=140), s)
    assert 'top 100' in planner.eligible(plan_row(Volume_Rank=float('nan')), s)
    assert 'spread' in planner.eligible(plan_row(Spread_Pct=0.8), s)
    assert 'depth' in planner.eligible(plan_row(Ask_Depth_2pct=20000), s)
    assert planner.eligible(plan_row(Bid_Depth_2pct=float('nan')), s) == 'no order book'
    assert 'wrapped' in planner.eligible(plan_row(Product='CBBTC-USD'), s)
    assert 'wrapped' in planner.eligible(plan_row(Product='USDT-USD'), s)
    assert 'score' in planner.eligible(plan_row(Day_Trade_Score=30), s)
    assert 'bearish' in planner.eligible(plan_row(Direction='Bearish'), s)
    off = TS(weekend_trading=False)
    assert 'weekend' in planner.eligible(plan_row(), off, weekend=True)


def test_fee_floor_on_target_1(tmp_path):
    # Target 1 101.5 over the 99 buy is 2.53%; the round trip is 1.00% (0.40 + 0.60)
    assert planner.eligible(plan_row(), TS(min_target_net_pct=1.0)) == ''
    assert 'under the fees + edge 3.00%' in planner.eligible(plan_row(), TS(min_target_net_pct=2.0))
    for bad in ({'min_target_net_pct': -1}, {'max_target1_pct': -0.5}, {'short_cooldown_days': -1}):
        f = tmp_path / 'trade_settings.json'
        f.write_text(json.dumps(bad))
        with pytest.raises(TradeConfigError):
            TradeSettings.load(f)


def test_position_size_counts_fees_and_weekend_half_size():
    s = TS(max_risk_per_trade=100, max_position_dollars=100000)
    full = planner.position_size([99.0], 94.0, s, 1.0, fee_pct=1.0)
    assert full == pytest.approx(100 / (5 + 0.99), rel=1e-4)
    assert planner.position_size([99.0], 94.0, s, 0.5, fee_pct=1.0) == pytest.approx(full / 2, rel=1e-4)
    capped = planner.position_size([99.0], 94.0, TS(max_risk_per_trade=1000, max_position_dollars=990), 1.0)
    assert capped == pytest.approx(10.0)
    assert planner.size_decimals(60000) == 8 and planner.size_decimals(0.00001) == 0


def test_entry_modes_and_exit_brackets():
    s = TS()
    row = plan_row(Entry_Style='Scale in')
    intents = planner.entry_intents(row, strategy.SCALE_IN, s, DAY)
    assert [i.limit_price for i in intents] == [99, 97, 95.5]
    assert len({i.client_order_id for i in intents}) == 3 and intents[0].client_order_id == 'oca261021SOLb1'
    assert intents[0].to_coinbase()['order_configuration']['limit_limit_gtc']['limit_price'] == '99'
    assert strategy.entry_mode(plan_row()) == strategy.FULL
    assert strategy.entry_mode(plan_row(Intraday_Trend='Bearish')) == strategy.BOTTOM
    assert strategy.entry_mode(plan_row(Intraday_Trend='Bearish', Higher_Low=True)) == strategy.SCALE_IN
    assert strategy.exit_mode(plan_row(Reward_Risk=1.0)) == strategy.TARGET1
    assert strategy.exit_mode(plan_row(Reward_Risk=1.6)) == strategy.SPLIT
    assert strategy.exit_mode(plan_row(Reward_Risk=2.5)) == strategy.LADDER
    ladder = planner.exit_intents('SOL-USD', 10.0, plan_row(), strategy.LADDER, DAY, stop_price=94)
    assert [x.limit_price for x in ladder] == [101.5, 104, 105, 106]
    assert sum(x.base_size for x in ladder) == pytest.approx(10.0)
    assert all(x.order_type == 'BRACKET' and x.stop_price == 94 for x in ladder)
    body = ladder[0].to_coinbase()['order_configuration']['trigger_bracket_gtc']
    assert body['stop_trigger_price'] == '94' and body['limit_price'] == '101.5'
    small = planner.exit_intents('SOL-USD', 0.25, plan_row(), strategy.LADDER, DAY, min_order_dollars=10)
    assert len(small) == 2                  # $25 of coins: chunks under $10 merged
    capped = planner.exit_intents('SOL-USD', 4.0, plan_row(), strategy.SPLIT, DAY, cap=102)
    assert [x.limit_price for x in capped] == [101.5, 102]


def test_peak_window_wraps_the_week():
    wed10 = datetime.datetime(2026, 10, 21, 10, 0)
    assert risk.in_peak_window(wed10, 57, 61) is True
    assert risk.in_peak_window(wed10, 60, 64) is False
    sun23 = datetime.datetime(2026, 10, 25, 23, 0)          # how 167
    assert risk.in_peak_window(sun23, 166, 2) is True
    assert risk.in_peak_window(wed10, None, 3) is None
    assert risk.in_peak_window(wed10, 60, 64, pad_hours=1) is False      # how 58
    assert risk.in_peak_window(wed10, 60, 64, pad_hours=2) is True       # widened to 58..66
    mon1 = datetime.datetime(2026, 10, 26, 1, 0)            # how 1
    assert risk.in_peak_window(mon1, 160, 166) is False
    assert risk.in_peak_window(mon1, 160, 166, pad_hours=2) is False
    assert risk.in_peak_window(mon1, 160, 166, pad_hours=4) is True      # 156..2, across the week's end
    assert risk.in_peak_window(wed10, 5, 5, pad_hours=2) is True         # start == end: the whole week


def test_agbrf_counts_every_day():
    days = agbrf.trading_days(datetime.date(2026, 10, 19), datetime.date(2026, 10, 25))
    assert len(days) == 7
    assert agbrf.next_trading_day(datetime.date(2026, 10, 24)) == datetime.date(2026, 10, 25)
    gp = agbrf.plan(TS(), datetime.date(2026, 10, 24), agbrf.fold({}, datetime.date(2026, 10, 24),
                                                                             TS()))
    assert gp.days_left == 2 and not gp.stop


# ---- the virtual broker (PAPER_COMPAT: open_crypto's paper rules) ----

def test_virtual_fills_only_on_closed_bars_after_placing(tmp_path):
    clock = Clock('10:02')
    s = TS()
    b = VirtualBroker(tmp_path / 'a.json', s, clock)
    bars = Bars(clock)
    bars.at('09:55', 100, 100.1, 98.0, 100)        # before the order: must not fill it
    b.update({'SOL-USD': bars('SOL-USD')})
    b.place({'product': 'SOL-USD', 'leg': 'b1', 'side': 'BUY', 'order_type': 'LIMIT', 'base_size': 10.0,
             'client_order_id': 'c1', 'limit_price': 99.0, 'stop_price': None, 'purpose': 'entry'})
    assert b.order('c1')['status'] == 'OPEN'
    assert b.cash() == pytest.approx(10000 - 990 * 1.004)
    bars.at('10:00', 100, 100.1, 98.5, 100)        # started before 10:02: still not counted
    clock.set('10:07')
    b.update({'SOL-USD': bars('SOL-USD')})
    assert b.order('c1')['status'] == 'OPEN'
    bars.at('10:05', 100, 100.1, 98.9, 99.5)       # forming at 10:07: not closed yet
    b.update({'SOL-USD': bars('SOL-USD')})
    assert b.order('c1')['status'] == 'OPEN'
    clock.set('10:11')
    b.update({'SOL-USD': bars('SOL-USD')})
    d = b.order('c1')
    assert d['status'] == 'FILLED' and d['filled_price'] == 99.0 and d['fee'] == pytest.approx(990 * 0.004)
    assert b.positions() == {'SOL-USD': 10.0}
    # a bracket: a bar touching both the stop and the target counts as the stop
    b.place({'product': 'SOL-USD', 'leg': 'x1', 'side': 'SELL', 'order_type': 'BRACKET', 'base_size': 10.0,
             'client_order_id': 'x1', 'limit_price': 101.0, 'stop_price': 97.0, 'purpose': 'exit'})
    with pytest.raises(BrokerError, match='free to sell'):
        b.place({'product': 'SOL-USD', 'leg': 'x2', 'side': 'SELL', 'order_type': 'BRACKET', 'base_size': 1.0,
                 'client_order_id': 'x2', 'limit_price': 101.0, 'stop_price': 97.0, 'purpose': 'exit'})
    bars.at('10:15', 100, 101.5, 96.5, 100)
    clock.set('10:21')
    b.update({'SOL-USD': bars('SOL-USD')})
    d = b.order('x1')
    assert d['status'] == 'FILLED' and d['filled_price'] == pytest.approx(97.0 * (1 - 0.0005))
    assert b.positions() == {}


# ---- the trader, end to end on the virtual broker ----

def test_virtual_day_entry_exits_and_flatten(env):
    tpaths, plan, clock, bars = env
    t = make_trader(env)
    assert 'entered SOL-USD (full' in t.cycle()
    state = t.ledger.state()
    (buy,) = state.open_orders('SOL-USD', 'entry')
    assert buy['limit_price'] == 99 and buy['base_size'] * 99 <= 3300.01
    # the dip fills the buy; the next cycle places the split exits
    bars.at('10:00', 100, 100.1, 98.6, 99.8)
    clock.set('10:10')
    t = make_trader(env)
    t.cycle()
    state = t.ledger.state()
    assert state.held()['SOL-USD'].qty == pytest.approx(buy['base_size'])
    exits = state.open_orders('SOL-USD', 'exit')
    assert [o['limit_price'] for o in exits] == [101.5, 104] and all(o['stop_price'] == 94 for o in exits)
    assert state.exit_modes['SOL-USD'] == strategy.SPLIT
    # Target 1 hits: the stop of the rest moves to break-even (cost plus the round trip fees)
    bars.at('10:15', 100, 101.6, 99.9, 101.2)
    clock.set('10:25')
    t = make_trader(env)
    t.cycle()
    state = t.ledger.state()
    (rest,) = state.open_orders('SOL-USD', 'exit')
    assert rest['stop_price'] == pytest.approx(99 * 1.01)
    # no second entry in the same coin today
    assert len([o for o in state.orders.values() if o['purpose'] == 'entry']) == 1
    # 23:55: flatten what is left at the last price
    bars.base = 100.5
    clock.set('23:55')
    t = make_trader(env)
    out = t.cycle()
    assert out.startswith('flatten (end of day): SOL-USD')
    state = t.ledger.state()
    assert not state.held() and not state.open_orders() and state.flattened
    pnl, fees = state.day_pnl(), state.fees()
    assert fees > 0 and pnl > 0
    assert t.broker.total_cash() == pytest.approx(10000 + pnl, abs=0.01)
    clock.set('23:58')
    assert make_trader(env).cycle().startswith('after the flatten')
    # the trader page
    assert cli.main(['report', '--mode', 'virtual', '--data-dir', str(tpaths.data_dir), '--plan-file', str(plan)],
                    clock=clock, env={}) == 0
    page = (tpaths.report_dir / 'cip_trader.inc.html').read_text()
    assert 'SOL-USD' in page and 'Virtual trading' in page and 'T1' in page
    head = json.loads((tpaths.report_dir / 'cip_trader.json').read_text())
    assert head['trades'] == 1 and head['wins'] == 1 and head['net'] == pytest.approx(pnl, abs=0.01)


def test_targets_capped_at_a_days_reach(env):
    tpaths, plan, clock, bars = env
    s = TS(max_target1_pct=1.5)
    assert 'entered SOL-USD (full' in make_trader(env, s).cycle()
    bars.at('10:00', 100, 100.1, 98.6, 99.8)
    clock.set('10:10')
    t = make_trader(env, s)
    t.cycle()
    exits = t.ledger.state().open_orders('SOL-USD', 'exit')
    # the split's 101.5 / 104 both cut to the cost + 1.5% (99 x 1.015), still over the 1% fee round trip
    assert exits and all(o['limit_price'] == pytest.approx(100.485, abs=0.01) for o in exits)
    assert all(o['stop_price'] == 94 for o in exits)


def test_entries_only_in_peak_hours_and_never_from_a_stale_plan(env):
    tpaths, plan, clock, bars = env
    write_plan(plan, [plan_row(Peak_Start_How=60, Peak_End_How=64)])
    t = make_trader(env)
    assert 'no new entries' in t.cycle()
    assert bars.calls == []                                   # nothing to watch: no bars fetched
    write_plan(plan, [plan_row(Trading_Day='2026-10-20')])
    assert 'no plan for today' in make_trader(env).cycle()
    write_plan(plan, [plan_row()])
    clock.set('22:30')                                        # after entry_end
    write_plan(plan, [plan_row(Peak_Start_How=70, Peak_End_How=72)])
    assert 'outside the entry window' in make_trader(env).cycle()


def test_working_entry_cancelled_when_peak_hours_end(env):
    tpaths, plan, clock, bars = env
    make_trader(env).cycle()
    clock.set('13:00')                                         # window 57-61 ends at 13:00 Wed
    t = make_trader(env)
    t.cycle()
    state = t.ledger.state()
    assert not state.open_orders()
    assert any(r['event'] == 'cancel_requested' and r['reason'] == 'peak hours ended' for r in t.ledger.records)


def test_bottom_mode_waits_for_a_higher_low_at_the_add_price(env):
    tpaths, plan, clock, bars = env
    for i in range(31):                                        # a steady 5 minute fall from 100 to 97
        m = 7 * 60 + 30 + 5 * i
        p = 100 - 0.1 * i
        bars.at(f"{m // 60:02d}:{m % 60:02d}", p + 0.05, p + 0.1, p - 0.1, p)
    t = make_trader(env)
    t.cycle()
    assert any(r['event'] == 'refused' and 'waiting for a bottom' in r['reason'] for r in t.ledger.records)
    assert not t.ledger.state().open_orders()


def test_kill_switch_and_daily_loss(env):
    tpaths, plan, clock, bars = env
    t = make_trader(env, kill_env={'OCA_TRADING_DISABLED': '1'})
    assert t.cycle().startswith('kill switch')
    assert not t.ledger.state().orders
    # a loss past max_daily_loss trips the switch and cancels the working buys
    t = make_trader(env, settings=TS(max_daily_loss=20))
    t.cycle()
    bars.at('10:00', 100, 100.1, 98.6, 99)
    bars.at('10:05', 99, 99, 97.5, 98)
    bars.base = 98
    clock.set('10:12')
    t = make_trader(env, settings=TS(max_daily_loss=20))
    t.cycle()
    assert tpaths.kill_file.exists()
    assert 'daily loss' in json.loads(tpaths.kill_file.read_text())['reason']
    clock.set('10:20')
    assert make_trader(env, settings=TS(max_daily_loss=20)).cycle().startswith('kill switch')


def test_weekend_half_size_and_week_wrap(env):
    tpaths, plan, clock, bars = env
    sat = datetime.date(2026, 10, 24)                         # how 5*24 = 120
    clock.set('10:00', sat)
    write_plan(plan, [plan_row(Trading_Day=sat.isoformat(), Weekend=True, Size_Factor=0.5,
                               Peak_Start_How=129, Peak_End_How=133)])
    t = make_trader(env)
    t.cycle()
    (buy,) = t.ledger.state().open_orders('SOL-USD', 'entry')
    assert buy['base_size'] * 99 == pytest.approx(3300 / 2, rel=0.01)


def test_full_size_on_weekends_when_the_plan_size_factor_is_off(env):
    tpaths, plan, clock, bars = env
    sat = datetime.date(2026, 10, 24)
    clock.set('10:00', sat)
    write_plan(plan, [plan_row(Trading_Day=sat.isoformat(), Weekend=True, Size_Factor=0.5,
                               Peak_Start_How=131, Peak_End_How=133)])
    t = make_trader(env, TS(use_plan_size_factor=False, peak_window_pad_hours=1))
    t.cycle()                                                 # how 130: inside only with the 1 hour pad
    (buy,) = t.ledger.state().open_orders('SOL-USD', 'entry')
    assert buy['base_size'] * 99 == pytest.approx(3300, rel=0.01)


def test_overtrading_guard_keeps_the_buys_it_counted(env):
    tpaths, plan, clock, bars = env
    write_plan(plan, [plan_row(DT_Rank=i + 1, Product=p) for i, p in enumerate(('SOL-USD', 'ETH-USD', 'AVAX-USD'))])
    t = make_trader(env)
    assert 'entered' in t.cycle()
    working = {o['product'] for o in t.ledger.state().open_orders(purpose='entry')}
    assert working == {'SOL-USD', 'ETH-USD', 'AVAX-USD'}
    clock.set('10:05')
    t = make_trader(env)
    note = t.cycle()
    assert 'overtrading guard' in note
    state = t.ledger.state()
    assert {o['product'] for o in state.open_orders(purpose='entry')} == working
    assert not [r for r in t.ledger.records if r['event'] == 'cancel_requested']
    gp = t.goal_plan(record=False)
    assert gp.stop_kind == 'entries' and not gp.cancels_working


def test_virtual_fills_in_the_repeated_hour_when_the_clocks_go_back(tmp_path):
    first = datetime.datetime(2026, 11, 1, 1, 50)                 # 01:50 EDT = 05:50 UTC
    clock = Clock()
    clock.now = first
    broker = VirtualBroker(tmp_path / 'account.json', TS(), clock)
    idx = pd.date_range('2026-11-01 05:00', '2026-11-01 06:05', freq='5min', tz='UTC')
    bars = pd.DataFrame({'Open': 100.0, 'High': 100.1, 'Low': 99.9, 'Close': 100.0}, index=idx)
    broker.update({'SOL-USD': bars})
    broker.place({'product': 'SOL-USD', 'leg': 'b1', 'side': 'BUY', 'order_type': 'LIMIT', 'base_size': 1.0,
                  'client_order_id': 'oca261101SOLb1', 'limit_price': 99.0, 'stop_price': None, 'purpose': 'entry'})
    bars.loc[pd.Timestamp('2026-11-01 06:00', tz='UTC'), 'Low'] = 98.5       # 01:00 EST, the second 01:00 hour
    clock.now = datetime.datetime(2026, 11, 1, 1, 10, fold=1)                # 01:10 EST = 06:10 UTC
    broker.update({'SOL-USD': bars})
    assert broker.order('oca261101SOLb1')['status'] == 'FILLED'


def test_what_yesterday_left_open_is_flattened_on_its_own_ledger(env):
    tpaths, plan, clock, bars = env
    prev = DAY - datetime.timedelta(days=1)                   # Tuesday: hour of the week 24 + hour
    write_plan(plan, [plan_row(Trading_Day=prev.isoformat(), Peak_Start_How=33, Peak_End_How=36)])
    clock.set('10:00', prev)
    t = make_trader(env)
    assert 'entered' in t.cycle()
    assert t.ledger.state().open_orders()                     # (say the 23:55 flatten never ran)
    clock.set('00:05', DAY)
    t = make_trader(env)
    t.cycle()
    old = Ledger(tpaths.ledger_file('virtual', prev))
    assert not old.state().open_orders() and old.state().flattened
    left = [r for r in t.ledger.records if r['event'] == 'left_over']
    assert left and left[0]['products'] == ['SOL-USD'] and left[0]['still'] == []
    assert not t.kill.tripped()


def test_reset_virtual_archives_the_account_and_starts_over(env):
    tpaths, plan, clock, bars = env
    t = make_trader(env)
    t.cycle()                                               # a working buy in the old account
    assert t.ledger.state().open_orders('SOL-USD', 'entry')
    t.broker.state['positions']['SOL-USD'] = 2.0            # and some coins, valued at the last price
    t.broker.save()
    mode_dir = tpaths.mode_dir('virtual')
    with pytest.raises(TradeConfigError, match='virtual account only'):
        cli.reset_virtual(tpaths, 'live', TS(), 50000, clock)
    assert cli.main(['reset-virtual', '--mode', 'virtual', '--cash', '50000', '--data-dir', str(tpaths.data_dir)],
                    clock=clock, env={}) == 0
    (archive,) = [d for d in mode_dir.iterdir() if d.name.startswith('archive_')]
    assert (archive / 'account.json').exists() and (archive / f'{DAY}.jsonl').exists()
    final = json.loads((archive / 'final.json').read_text())
    assert final['start_cash'] == 10000 and final['positions']['SOL-USD']['value'] == pytest.approx(200, rel=0.01)
    assert final['equity'] == pytest.approx(final['cash'] + final['positions']['SOL-USD']['value'])
    assert final['open_orders'] == 1
    assert not list(mode_dir.glob('*.jsonl'))               # the new run starts with no ledgers
    acct = json.loads(tpaths.account_file('virtual').read_text())
    assert acct['cash'] == acct['start_cash'] == 50000 and acct['positions'] == {} and acct['orders'] == {}
    assert acct['previous']['archive'] == archive.name
    t = make_trader(env)
    t.cycle()
    assert t.ledger.state().start_cash == 50000
    cli.write_report(t, tpaths)
    html = (tpaths.report_dir / 'cip_trader.inc.html').read_text()
    assert 'Earlier run' in html and '50,000.00' in html


def test_a_broker_reject_refuses_the_coin_and_never_trips_the_kill_switch(env):
    # 11/19 replay: a virtual ORDER_TOO_LARGE retried every cycle tripped the kill switch (5 errors in a row)
    tpaths, plan, clock, bars = env
    calls = []

    def run():
        t = make_trader(env, settings=TS(max_api_errors=2))
        real = t.broker.place

        def place(order):
            calls.append(order['client_order_id'])
            raise BrokerError('%s: size over 1%% of the 24 h volume' % order['client_order_id'], status=400,
                              code='ORDER_TOO_LARGE', error_class='reject')
        t.broker.place = place
        return t, t.cycle()
    for hhmm in ('10:00', '10:05', '10:10', '10:15'):
        clock.set(hhmm)
        t, note = run()
    assert len(calls) == 1                                    # tried once, then refused for the day
    assert not tpaths.kill_file.exists()
    events = [r['event'] for r in t.ledger.records]
    assert events.count('rejected') == 1 and 'error' not in events
    assert any(r['event'] == 'refused' and 'ORDER_TOO_LARGE' in r['reason'] for r in t.ledger.records)


def test_an_infra_error_still_counts_toward_the_kill_switch(env):
    tpaths, plan, clock, bars = env
    for hhmm in ('10:00', '10:05'):
        clock.set(hhmm)
        t = make_trader(env, settings=TS(max_api_errors=2))

        def place(order):
            raise BrokerError('timeout', status=None, code='TIMEOUT', error_class='infra')
        t.broker.place = place
        t.cycle()
    assert tpaths.kill_file.exists()



# ---- an AI policy core (11/27, oca_prod d4c1a69 / 8911839 / a64dd29 / af40bac: trader.h apply_agent_policy) ----

def _policy_core(tpaths, caps, entries, at='09:50'):
    """A core root with etc/agent_policy.on, the agent's caps and one applied trade plan of DAY."""
    root = tpaths.data_dir
    (root / 'etc').mkdir(parents=True, exist_ok=True)
    (root / 'etc' / 'agent_policy.on').write_text('')
    (root / 'agent' / DAY.isoformat()).mkdir(parents=True, exist_ok=True)
    (root / 'agent' / 'policy.json').write_text(json.dumps({'caps': caps, 'history': []}))
    with open(root / 'agent' / DAY.isoformat() / 'decisions.jsonl', 'a') as f:
        f.write(json.dumps({'time': '%sT%s:00' % (DAY.isoformat(), at), 'point': 'trade_plan', 'status': 'applied',
                            'entries': entries}) + '\n')


def _policy_trader(env, **kw):
    t = make_trader(env, TS(goal_enabled=True, **kw))
    t.agent_cfg = {'enabled': True, 'own_trades': True}
    return t


def test_policy_core_trades_on_the_agents_caps_and_dollars(env):
    tpaths, plan, clock, bars = env
    _policy_core(tpaths, {'max_open_positions': 2},
                 [{'product': 'SOL-USD', 'buy': 100.0, 'stop': 94.0, 'target': 104.0, 'reason': 'x', 'dollars': 500}])
    t = _policy_trader(env, max_position_dollars=100, max_risk_per_trade=5)
    t.cycle()
    assert t.policy_mode and not t.settings.goal_enabled and t.settings.max_open_positions == 2
    assert t.settings.max_position_dollars == 1e15 and t.settings.max_daily_loss == 1e15
    em = [r for r in t.ledger.records if r['event'] == 'entry_mode']
    assert len(em) == 1 and em[0]['mode'] == strategy.FULL and em[0]['position_dollars'] == 500
    assert em[0]['ai_plan'] == DAY.isoformat() + 'T09:50:00'
    placed = [r['intent'] for r in t.ledger.records if r['event'] == 'placed']
    assert len(placed) == 1 and 450 < placed[0]['base_size'] * placed[0]['limit_price'] <= 500


def test_policy_core_trades_a_day_cap_counts_filled_entries(env):
    tpaths, plan, clock, bars = env
    _policy_core(tpaths, {'max_trades_per_day': 1},
                 [{'product': 'SOL-USD', 'buy': 100.0, 'stop': 94.0, 'target': 104.0, 'reason': 'x'},
                  {'product': 'ETH-USD', 'buy': 100.0, 'stop': 94.0, 'target': 104.0, 'reason': 'y'}])
    write_plan(plan, [plan_row(), plan_row(Product='ETH-USD', DT_Rank=2)])
    t = _policy_trader(env, max_position_dollars=1000)
    t.cycle()
    assert [r['product'] for r in t.ledger.records if r['event'] == 'entry_mode'] == ['SOL-USD']
    refused = {r['product']: r['reason'] for r in t.ledger.records if r['event'] == 'refused'}
    assert refused.get('ETH-USD') == "the agent's cap of 1 trades a day reached"
    assert not tpaths.kill_file.exists()


def test_policy_core_cancels_a_working_buy_the_newest_plan_drops(env):
    tpaths, plan, clock, bars = env
    _policy_core(tpaths, {}, [{'product': 'SOL-USD', 'buy': 90.0, 'stop': 85.0, 'target': 104.0, 'reason': 'x'}])
    t = _policy_trader(env)
    t.cycle()
    assert t.ledger.state().open_orders('SOL-USD', 'entry')
    _policy_core(tpaths, {}, [{'product': 'ETH-USD', 'buy': 90.0, 'stop': 85.0, 'target': 104.0, 'reason': 'y'}],
                 at='10:00')
    clock.set('10:05')
    t = _policy_trader(env)
    t.cycle()
    assert not t.ledger.state().open_orders('SOL-USD', 'entry')
    assert any(r['event'] == 'cancel_requested' and r['reason'] == "not in the AI's newest plan"
               for r in t.ledger.records)


def test_no_policy_without_the_flag(env):
    tpaths, plan, clock, bars = env
    _policy_core(tpaths, {'max_open_positions': 2},
                 [{'product': 'SOL-USD', 'buy': 100.0, 'stop': 94.0, 'target': 104.0, 'reason': 'x'}])
    (tpaths.data_dir / 'etc' / 'agent_policy.on').unlink()
    t = _policy_trader(env)
    t.cycle()
    assert not t.policy_mode and t.settings.goal_enabled


load_tests = collect(globals())
