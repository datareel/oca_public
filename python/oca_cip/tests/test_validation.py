# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""open_crypto's CIP validation and confidence tests (tests/test_validation.py), unchanged, run under unittest."""

import datetime
import json

import pandas as pd

from oca_cip import cli, confidence, validate
from oca_cip.config import Paths, Settings
from oca_cip.pipeline import run, run_confidence, run_validation
from oca_trader.tests.pytest_compat import collect, pytest

from . import fakes

TZ = 'America/New_York'
DAY = datetime.date(2026, 10, 21)                     # a Wednesday
AFTER = pd.Timestamp('2026-10-22 05:00', tz='UTC')    # 01:00 ET the next day: the 00:20 validation run, roughly


def bars(rows, start='2026-10-21 09:00'):
    """5 minute bars from (open, high, low, close) tuples, US Eastern."""
    idx = pd.date_range(pd.Timestamp(start, tz=TZ), periods=len(rows), freq='5min')
    return pd.DataFrame(rows, columns=['Open', 'High', 'Low', 'Close'], index=idx).assign(Volume=1.0)


PLAN = {'Buy_Start': 100, 'Add_Price': 98, 'Stop_Exit': 95, 'Sell_Target_1': 103, 'Sell_Target_2': 105,
        'Sell_Target_3': 107, 'Sell_Target_4': 110}


def test_simulate_dips_hits_targets_and_flattens():
    b = bars([(101, 101, 99.5, 100), (100, 100.5, 97.5, 98), (98, 103.5, 98, 103), (103, 105.2, 102, 105),
              (105, 105, 101, 102)])
    sim = validate.simulate(PLAN, b, 1000)
    assert sim['Entered'] and sim['Invested'] == 1000 and sim['Targets_Hit'] == 2
    avg = 1000 / (500 / 100 + 500 / 98)
    assert sim['Average_Entry'] == pytest.approx(avg)
    # half the coins sold at T1 and T2, the rest flattened at the last close (above the break-even stop)
    coins = 500 / 100 + 500 / 98
    expect = coins / 4 * 103 + coins / 4 * 105 + coins / 2 * 102 - 1000
    assert sim['Net_Dollars'] == pytest.approx(round(expect, 2))
    assert validate.classify(sim)[0] == 'Win'


def test_simulate_is_pessimistic_and_moves_the_stop_to_break_even():
    both = bars([(101, 101, 99, 100), (100, 104, 94, 95)])          # stop and T1 in the same bar: the stop
    sim = validate.simulate(PLAN, both, 1000)
    assert sim['Stopped'] and sim['Targets_Hit'] == 0 and sim['Net_Pct'] < 0
    be = bars([(101, 101, 99.9, 100.5), (100.5, 105.5, 100.5, 105), (105, 105, 99, 99.5)])
    sim = validate.simulate({**PLAN, 'Add_Price': None}, be, 1000)
    assert sim['Targets_Hit'] == 2 and sim['Stopped']               # stopped at cost (100) after T2
    assert sim['Net_Dollars'] == pytest.approx(round(10 / 4 * 103 + 10 / 4 * 105 + 5 * 100 - 1000, 2))


def test_simulate_enters_only_in_the_window():
    b = bars([(101, 101, 99, 100), (100, 104, 100, 103)])           # Wed 09:00 and 09:05
    wed9 = 2 * 24 + 9
    assert not validate.simulate(PLAN, b, 1000, (wed9 + 1, wed9 + 3))['Entered']
    assert validate.simulate(PLAN, b, 1000, (wed9, wed9 + 3))['Entered']
    sunday_night = pd.Timestamp('2026-10-25 23:00', tz=TZ)            # how 167, a window wrapping the week
    assert validate.in_window(sunday_night, 165, 2) and not validate.in_window(sunday_night, 2, 165)
    assert validate.classify(validate.simulate(PLAN, b, 1000, (wed9 + 1, wed9 + 3)))[0] == 'No entry'


def test_day_bars_start_after_the_list_and_stop_at_the_flatten():
    b = bars([(1, 1, 1, 1)] * 300, start='2026-10-21 00:00')         # 00:00 - 24:55
    later = validate.day_bars(b, DAY, pd.Timestamp('2026-10-21 10:32'), '23:55')
    assert later.index[0] == pd.Timestamp('2026-10-21 10:30', tz=TZ)
    assert later.index[-1] == pd.Timestamp('2026-10-21 23:50', tz=TZ)


@pytest.fixture
def validated(tmp_path):
    paths = Paths(tmp_path)
    listed = run([], Settings(), paths, fakes.FakeProvider(), fakes.END)           # Wed 10:30 ET: list for the 21st
    provider = fakes.FakeProvider(extend_to=AFTER)
    result = run_validation(paths, provider, DAY, AFTER)
    return paths, listed, result, provider


def test_validation_replays_the_list_and_its_blocks(validated):
    paths, listed, result, _ = validated
    assert result.list_time == datetime.datetime(2026, 10, 21, 10, 30)
    assert [r['Product'] for r in result.rows] == [r['Product'] for r in listed.daytrade]
    assert {r['Outcome'] for r in result.rows} <= {'Win', 'Loss', 'Loss (stopped)', 'Breakeven', 'No entry'}
    v = paths.validation
    for name in ['cip_validation_2026-10-21.csv', 'cip_validation_blocks_2026-10-21.csv',
                 'cip_validation_2026-10-21.inc.html', 'cip_validation_latest.inc.html', 'cip_validation_latest.html',
                 'learning.jsonl', 'learning_blocks.jsonl']:
        assert (v / name).is_file(), name
    blocks = pd.read_csv(v / 'cip_validation_blocks_2026-10-21.csv')
    # the list was made at 10:30: the Asia and Europe blocks were over, US and later ones are replayed
    assert set(blocks['Block']) == {'US', 'US evening', 'Asia evening'}
    assert (blocks.loc[blocks['Block'] != 'US', 'Shift'] != 1.0).all()
    html = (v / 'cip_validation_latest.inc.html').read_text()
    assert 'CIP validation' in html and 'block by block' in html


def test_validation_again_replaces_the_day(validated):
    paths, _, result, provider = validated
    first = (paths.validation / 'learning.jsonl').read_text().splitlines()
    run_validation(paths, provider, DAY, AFTER)
    again = (paths.validation / 'learning.jsonl').read_text().splitlines()
    assert len(again) == len(first) == len(result.rows)
    assert all(json.loads(line)['trading_day'] == '2026-10-21' for line in again)


def test_confidence_model_from_the_learning_databases(validated):
    paths, *_ = validated
    model = run_confidence(paths, AFTER, 60)
    assert model['records'] == len(validated[2].rows) and model['days'] == 1
    assert model['confidence']['provisional'] and model['plans']
    assert [b['group'] for b in model['blocks']] == ['US', 'US evening', 'Asia evening']
    saved = json.loads((paths.validation / 'cip_confidence.json').read_text())
    assert saved['overall']['picks'] == len(validated[2].rows)
    assert 'CIP confidence' in (paths.validation / 'cip_confidence.inc.html').read_text()


def test_confidence_level_and_plans():
    rec = [{'trading_day': f'2026-10-{d:02d}', 'entered': True, 'net_pct': 0.02 if d % 3 else -0.03,
            'net_dollars': 20.0 if d % 3 else -30.0, 'predicted_score': 50 + d,
            'features': {'Collapse_Risk': 'High' if d % 2 else 'Low', 'Warning_Count': d % 2, 'Weekend': False}}
           for d in range(1, 31)]
    overall = confidence._rate(rec)
    assert overall['taken'] == 30 and overall['wins'] == 20
    level = confidence.confidence_level(overall, confidence.calibration(rec))
    assert not level['provisional'] and 0 < level['score'] <= 100
    assert confidence.confidence_level(confidence._rate([]), [])['label'] == 'No data'
    blocks = confidence.blocks([{'block': 'US', 'in_peak': True, 'entered': True, 'net_pct': 0.01, 'net_dollars': 10}] * 5
                               + [{'block': 'Asia', 'in_peak': False, 'entered': True, 'net_pct': -0.01,
                                   'net_dollars': -10}] * 5)
    text = ' '.join(confidence.plans(overall, confidence.patterns(rec), confidence.calibration(rec), blocks))
    assert 'US block is the strongest' in text


def test_validation_with_no_list(tmp_path):
    result = run_validation(Paths(tmp_path), fakes.FakeProvider(), DAY, AFTER)
    assert result.list_time is None and not result.rows


def test_cli_validate_and_confidence(tmp_path):
    run([], Settings(), Paths(tmp_path), fakes.FakeProvider(), fakes.END)
    provider = fakes.FakeProvider(extend_to=AFTER)
    args = ['--data-dir', str(tmp_path), '--log-level', 'WARNING']
    assert cli.main(args + ['--validate'], provider=provider, now=AFTER) == cli.EXIT_OK      # last = the 21st
    assert (tmp_path / 'screeners/cip/validation/cip_confidence.json').is_file()
    assert cli.main(args + ['--confidence'], now=AFTER) == cli.EXIT_OK
    assert cli.main(args + ['--validate', '2026-10-01'], provider=provider, now=AFTER) == cli.EXIT_FAILED
    assert cli.main(args + ['--validate', '21/10/2026']) == cli.EXIT_USAGE
    assert cli.main(args + ['--validate-cutoff', '25:00', '--confidence']) == cli.EXIT_USAGE


def test_validation_trades_like_the_trader_with_fees():
    from oca_trader.settings import TradeSettings
    s = TradeSettings()
    pick = {**PLAN, 'Entry_Style': 'Scale in', 'Reward_Risk': 1.6, 'Collapse_Risk': 'Low', 'Direction': 'Bullish'}
    traded = validate.trader_plan(pick, s)
    assert traded['Entry_Mode'] == 'scale_in' and traded['Legs'] == [100, 98, 96.5]
    assert traded['Exit_Mode'] == 'split' and traded['Targets'] == [103, 105] and traded['Breakeven_After'] == 1
    full = validate.trader_plan({**pick, 'Entry_Style': 'Full size', 'Reward_Risk': 2.5}, s)
    assert full['Legs'] == [100] and full['Exit_Mode'] == 'ladder' and full['Breakeven_After'] == 2
    # one buy at 100 (maker), everything at Target 1 = 103 (maker): 3% gross less 0.4% on each side
    one = {**PLAN, 'Legs': [100], 'Targets': [103], 'Breakeven_After': 0}
    b = bars([(101, 101, 99.5, 100), (100, 103.5, 100, 103)])
    sim = validate.simulate(one, b, 1000, fees=(0.4, 0.6, 0.05))
    assert sim['Fees'] == pytest.approx(4 + 10.3 * 0.4, abs=0.01)
    assert sim['Net_Dollars'] == pytest.approx(30 - 4 - 4.12, abs=0.01)
    # a stop pays taker and slippage
    stopped = validate.simulate(one, bars([(101, 101, 99.5, 100), (100, 100, 94, 94.5)]), 1000, fees=(0.4, 0.6, 0.05))
    assert stopped['Stopped'] and stopped['Net_Dollars'] == pytest.approx(
        10 * 95 * 0.9995 * (1 - 0.006) - 1000 - 4, abs=0.01)


load_tests = collect(globals())
