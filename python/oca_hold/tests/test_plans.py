# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The TAM / FAM plan engine: plan creation, hour by hour tracking, warnings, time limits and the plan book."""

import os
import sys

import pandas as pd


from oca_hold import plans as P
from oca_hold.data import close_time, next_close, weekly_bars
from oca_trader.tests.pytest_compat import collect, pytest

NOW = pd.Timestamp('2026-10-23 14:00', tz='America/New_York')


def levels(entry_high=100.0, **kw):
    out = {'entry_low': entry_high - 5, 'entry_high': entry_high, 'entry_by': NOW + pd.Timedelta(days=7),
           'entry_weight': 0.5, 'adds': [('Average down 1', 90.0, 0.25), ('Average down 2', 80.0, 0.25)],
           'stop': 70.0, 'stop_rule': 'low', 'stop_text': 'any trade',
           'targets': [('Sell 1', 120.0, 1 / 3, NOW + pd.Timedelta(days=10)),
                       ('Sell 2', 140.0, 0.5, NOW + pd.Timedelta(days=20)),
                       ('Sell 3', 170.0, 1.0, NOW + pd.Timedelta(days=40))],
           'time_stop': NOW + pd.Timedelta(days=21), 'time_stop_text': 'sell if Sell 1 is not reached',
           'max_hold': NOW + pd.Timedelta(days=90), 'breakeven_after': 1, 'cooldown_days': 3}
    out.update(kw)
    return out


def bars(rows, start=NOW + pd.Timedelta(hours=1)):
    """[(open, high, low, close)] as hourly bars from `start`."""
    idx = pd.date_range(start.floor('h'), periods=len(rows), freq='h', name='Time')
    return pd.DataFrame(rows, columns=['Open', 'High', 'Low', 'Close'], index=idx)


def row(**kw):
    return {'Product': 'SOL-USD', 'Name': 'Solana', 'Score': 70, 'Rating': 'PULLBACK', 'Reasons': 'test', **kw}


def test_daily_and_weekly_close_times_are_eastern():
    assert next_close(NOW) == pd.Timestamp('2026-10-23 20:00', tz='America/New_York')       # 00:00 UTC, summer
    assert next_close('2026-12-23 14:00', 2) == pd.Timestamp('2026-12-25 19:00', tz='America/New_York')  # winter
    idx = pd.date_range('2026-10-01', periods=24, freq='D', tz='UTC')
    d = pd.DataFrame({'Open': 1.0, 'High': 2.0, 'Low': 0.5, 'Close': range(24), 'Volume': 1.0}, index=idx)
    w = weekly_bars(d)          # Oct 24 (Sat) is the last bar: the week ending Sun Oct 25 is still forming
    assert w.index[-1] == pd.Timestamp('2026-10-18', tz='UTC') and w['Close'].iloc[-1] == 17
    assert close_time(w.index[-1]) == pd.Timestamp('2026-10-18 20:00', tz='America/New_York')


def test_waiting_plan_fills_adds_sells_and_moves_the_stop():
    plan = P.new_plan('tam', 'SOL-USD', NOW, 104.0, row(), levels())
    assert plan['status'] == 'WAITING' and plan['held'] == 0
    status, todo = P.action(plan, 104.0)
    assert status == 'WAIT FOR ENTRY' and 'in the zone 95 to 100 by Fri Oct 30 2026 14:00 ET' in todo
    h = bars([(104, 105, 99, 100),      # entry at 100
              (100, 100, 89, 90),       # average down 1 at 90
              (90, 121, 90, 120),       # Sell 1 at 120: a third; stop to break-even
              (120, 120, 85, 86)])      # back under break-even: stopped (no more adds after Sell 1)
    P.track(plan, h, NOW + pd.Timedelta(hours=5))
    assert plan['filled_weight'] == pytest.approx(0.75)
    assert P.average_cost(plan) == pytest.approx((0.5 * 100 + 0.25 * 90) / 0.75)
    assert plan['targets'][0]['hit'] and plan['adds'][1]['filled'] is None
    assert plan['status'] == 'STOPPED'
    be = P.average_cost(plan) * (1 + 2 * P.FEE)
    assert plan['close_price'] == pytest.approx(be)
    sold = 0.75 / 3
    expect = (sold * 120 + (0.75 - sold) * be) / (0.5 * 100 + 0.25 * 90) - 1
    assert plan['result_pct'] == pytest.approx(expect)
    kinds = [e['kind'] for e in plan['events']]
    assert kinds == ['issued', 'buy', 'buy', 'sell', 'stop', 'sell', 'close']
    assert plan['events'][1]['time'].startswith('2026-10-23T15:00')


def test_buy_now_plan_is_bought_at_issue_and_a_bar_touching_stop_and_target_is_the_stop():
    plan = P.new_plan('tam', 'SOL-USD', NOW, 99.0, row(Rating='BUY'), levels())
    assert plan['status'] == 'OPEN' and plan['entered'].startswith('2026-10-23T14:00')
    P.track(plan, bars([(99, 125, 60, 100)]), NOW + pd.Timedelta(hours=2))
    assert plan['status'] == 'STOPPED' and plan['targets'][0]['hit'] is None
    assert plan['close_price'] == 70.0


def test_all_sell_points_close_the_plan():
    plan = P.new_plan('tam', 'SOL-USD', NOW, 99.0, row(), levels())
    P.track(plan, bars([(99, 130, 98, 125), (125, 175, 124, 172)]), NOW + pd.Timedelta(hours=3))
    assert [t['hit'] is not None for t in plan['targets']] == [True, True, True]
    assert plan['status'] == 'CLOSED' and plan['held'] == 0
    assert plan['result_pct'] == pytest.approx((1 / 6 * 120 + 1 / 6 * 140 + 1 / 6 * 170) / (0.5 * 99) - 1)


def test_bars_before_the_last_check_are_not_replayed():
    plan = P.new_plan('tam', 'SOL-USD', NOW, 104.0, row(), levels())
    plan['checked'] = P.iso(NOW + pd.Timedelta(hours=3))
    P.track(plan, bars([(104, 104, 90, 95), (104, 104, 103, 104), (104, 105, 103, 104)]), NOW + pd.Timedelta(hours=4))
    assert plan['status'] == 'WAITING'


def test_expiry_cancel_and_time_stop():
    plan = P.new_plan('tam', 'SOL-USD', NOW, 104.0, row(), levels())
    P.update(plan, None, [], NOW + pd.Timedelta(days=8), 104.0)
    assert plan['status'] == 'EXPIRED' and plan['closed'].startswith('2026-10-30T14:00')

    plan = P.new_plan('tam', 'SOL-USD', NOW, 104.0, row(), levels())
    sell = {'code': 'below_sma50', 'level': 'SELL', 'text': 'under the 50 day', 'time': NOW, 'price': 101.0}
    P.update(plan, None, [sell], NOW + pd.Timedelta(hours=6), 101.0)
    assert plan['status'] == 'CANCELLED'

    plan = P.new_plan('tam', 'SOL-USD', NOW, 99.0, row(), levels())
    P.update(plan, None, [], NOW + pd.Timedelta(days=22), 101.0)
    assert plan['status'] == 'SOLD' and plan['close_reason'].startswith('Time stop')
    assert plan['result_pct'] == pytest.approx(101 / 99 - 1)


def test_sell_warning_closes_at_the_daily_close_and_trim_sells_a_third():
    plan = P.new_plan('tam', 'SOL-USD', NOW, 99.0, row(), levels())
    trim = {'code': 'rsi_hot', 'level': 'TRIM', 'text': 'RSI 82', 'time': NOW + pd.Timedelta(hours=6), 'price': 110.0}
    P.update(plan, None, [trim], NOW + pd.Timedelta(hours=7), 111.0)
    assert plan['status'] == 'OPEN' and 'rsi_hot' in plan['warnings']
    assert plan['held'] == pytest.approx(0.5 * 2 / 3) and plan['proceeds'] == pytest.approx(0.5 / 3 * 110)
    status, todo = P.action(plan, 111.0)
    assert status == 'TRIM' and 'A third was sold at 110' in todo
    since = plan['warnings']['rsi_hot']['since']
    hot = {'code': 'blowoff', 'level': 'TRIM', 'text': '4 ATR', 'time': NOW + pd.Timedelta(hours=6), 'price': 110.0}
    P.update(plan, None, [trim, hot], NOW + pd.Timedelta(hours=8), 111.0)
    assert plan['warnings']['rsi_hot']['since'] == since                 # the first time it fired is kept
    assert plan['held'] == pytest.approx(0.5 * 4 / 9)                     # a new TRIM sells another third
    P.update(plan, None, [trim, hot], NOW + pd.Timedelta(hours=9), 111.0)
    assert plan['held'] == pytest.approx(0.5 * 4 / 9)                     # the same warnings sell nothing more
    sell = {'code': 'below_sma50', 'level': 'SELL', 'text': 'under the 50 day', 'time': NOW + pd.Timedelta(hours=30),
            'price': 95.0}
    P.update(plan, None, [sell], NOW + pd.Timedelta(hours=31), 94.0)
    assert plan['status'] == 'SOLD' and plan['close_price'] == 95.0
    assert plan['closed'].startswith('2026-10-24T20:00')


def test_warnings_count_only_after_the_entry_and_trim_waits_for_a_position():
    waiting = P.new_plan('tam', 'SOL-USD', NOW, 104.0, row(), levels())
    trim = {'code': 'rsi_hot', 'level': 'TRIM', 'text': 'RSI 82', 'time': NOW - pd.Timedelta(hours=18), 'price': 104}
    watch = {'code': 'sar_down', 'level': 'WATCH', 'text': 'SAR', 'time': NOW - pd.Timedelta(hours=18), 'price': 104}
    P.apply_warnings(waiting, [trim, watch], NOW, 104.0)
    assert list(waiting['warnings']) == ['sar_down']
    bought = P.new_plan('tam', 'SOL-USD', NOW, 99.0, row(Rating='BUY'), levels())
    old_sell = {'code': 'below_sma50', 'level': 'SELL', 'text': 'x', 'time': NOW - pd.Timedelta(hours=18), 'price': 98}
    P.apply_warnings(bought, [trim, old_sell], NOW + pd.Timedelta(hours=1), 99.0)
    assert bought['status'] == 'OPEN' and not bought['warnings']     # yesterday's close is not this position's


def test_weekly_close_stop():
    lv = levels(stop_rule='weekly_close', stop=70.0)
    plan = P.new_plan('fam', 'SOL-USD', NOW, 99.0, row(), lv)
    P.track(plan, bars([(99, 99, 60, 75)]), NOW + pd.Timedelta(hours=2))
    assert plan['status'] == 'OPEN'                                      # an hourly low under the stop is not it
    idx = pd.DatetimeIndex([pd.Timestamp('2026-10-25', tz='UTC'), pd.Timestamp('2026-11-01', tz='UTC')])
    weekly = pd.DataFrame({'Open': [99, 80], 'High': [99, 80], 'Low': [60, 60], 'Close': [72, 65], 'Volume': 1},
                          index=idx)
    P.weekly_stop(plan, weekly, close_time)
    assert plan['status'] == 'STOPPED' and plan['close_price'] == 65
    assert plan['closed'].startswith('2026-11-01T19:00')                 # Sunday's daily close, winter time


def test_book_round_trip_retire_and_cooldown(tmp_path):
    path = tmp_path / 'tam_plans.json'
    book = P.load_book(path)
    plan = P.new_plan('tam', 'SOL-USD', NOW, 99.0, row(), levels())
    book['active']['SOL-USD'] = plan
    P.track(plan, bars([(99, 99, 60, 65)]), NOW + pd.Timedelta(hours=2))
    done = P.retire(book, NOW + pd.Timedelta(hours=2))
    assert [p['product'] for p in done] == ['SOL-USD'] and not book['active']
    assert P.cooling(book, 'SOL-USD', NOW + pd.Timedelta(days=2))
    assert not P.cooling(book, 'SOL-USD', NOW + pd.Timedelta(days=4))
    P.save_book(path, book)
    again = P.load_book(path)
    assert again['closed'][0]['status'] == 'STOPPED'
    path.write_text('{not json')
    assert P.load_book(path) == {'active': {}, 'closed': [], 'cooldown': {}}
    assert (tmp_path / 'tam_plans.json.bad').exists()


def test_only_a_broken_setup_cools_the_coin_down():
    book = {'active': {}, 'closed': [], 'cooldown': {}}
    left = P.new_plan('fam', 'UNI-USD', NOW, 110.0, row(), levels())          # waiting for its entry
    P.close(left, 'Cancelled: no longer in the top 10 before the entry', None, NOW, 'CANCELLED')
    signal = P.new_plan('fam', 'PUMP-USD', NOW, 110.0, row(), levels())
    P.apply_warnings(signal, [{'code': 'x', 'level': 'SELL', 'text': 'broken', 'time': NOW, 'price': 110.0}], NOW, 110.0)
    assert signal['status'] == 'CANCELLED'
    book['active'] = {'UNI-USD': left, 'PUMP-USD': signal}
    P.retire(book, NOW)
    assert not P.cooling(book, 'UNI-USD', NOW + pd.Timedelta(hours=1))
    assert P.cooling(book, 'PUMP-USD', NOW + pd.Timedelta(hours=1))


def test_hour_floor_on_the_fall_back_night():
    """2026-11-01 01:00 ET happens twice: flooring in Eastern raised 'Cannot infer dst time' (OCA TAM failed every
    run from 11/01 01:37 to the fix)."""
    import pandas as pd
    from oca_hold.data import floor_hour
    assert str(floor_hour(pd.Timestamp('2026-11-01T01:37:01-04:00'))) == '2026-11-01 01:00:00-04:00'
    assert str(floor_hour(pd.Timestamp('2026-11-01T01:37:01-05:00'))) == '2026-11-01 01:00:00-05:00'
    assert str(floor_hour('2026-11-01 01:37')) == '2026-11-01 01:00:00-04:00'
    assert str(floor_hour('2026-03-08 02:30')) == '2026-03-08 03:00:00-04:00'      # the spring gap shifts forward


load_tests = collect(globals())
