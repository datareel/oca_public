# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""open_crypto's CIP tests (tests/test_oca_cip.py) as unittest: the same cases and the same expected values."""

import datetime
import json
import tempfile
import unittest
from pathlib import Path

import pandas as pd

from oca_cip import cli, daytrade, signals
from oca_cip.config import Paths, Settings, normalize_product
from oca_cip.marketdata import daily_bars, to_ohlcv
from oca_cip.pipeline import run
from oca_cip.universe import build_universe, gainers

from . import fakes

NOW = fakes.END


class PiecesTest(unittest.TestCase):
    def test_normalize_product(self):
        self.assertEqual(normalize_product('btc'), 'BTC-USD')
        self.assertEqual(normalize_product('eth-usdc'), 'ETH-USDC')
        with self.assertRaises(ValueError):
            normalize_product('BTC USD')

    def test_px_rounds_small_and_big_prices(self):
        self.assertEqual(signals.px(67123.456789), 67123.5)
        self.assertAlmostEqual(signals.px(0.0000123456789), 0.0000123457, places=12)

    def test_to_ohlcv_and_daily_bars_use_eastern_days(self):
        h = to_ohlcv(fakes.hourly_candles('BTC-USD', days=3))
        self.assertEqual(str(h.index.tz), 'America/New_York')
        d = daily_bars(h)
        self.assertEqual(d['Bars'].max(), 24)
        self.assertEqual(d.index[-1].date(), datetime.date(2026, 10, 21))
        self.assertEqual(d.loc[d.index[1], 'Open'], h[h.index.date == d.index[1].date()]['Open'].iloc[0])

    def test_trading_day(self):
        for now, day, label, weekend in [
                ('2026-10-21 14:00', datetime.date(2026, 10, 21), 'today', False),
                ('2026-10-22 03:58', datetime.date(2026, 10, 22), 'tomorrow', False),
                ('2026-10-24 15:00', datetime.date(2026, 10, 24), 'today', True)]:
            self.assertEqual(daytrade.trading_day(pd.Timestamp(now, tz='UTC')), (day, label, weekend), now)

    def test_trading_day_matches_oca_common_clock(self):
        from oca_common import clock
        for now in ('2026-10-21 14:00', '2026-10-22 03:58', '2026-10-24 15:00', '2026-11-19 04:55'):
            t = pd.Timestamp(now, tz='UTC')
            self.assertEqual(daytrade.trading_day(t), clock.plan_day(t.to_pydatetime()), now)

    def test_peak_points(self):
        self.assertEqual(signals.peak_points({'state': 'in', 'hours_left': 2}), 10)
        self.assertEqual(signals.peak_points({'state': 'next', 'hours_until': 1}), 7)
        self.assertEqual(signals.peak_points({'state': 'next', 'hours_until': 5}), 4)
        self.assertEqual(signals.peak_points({'state': 'next', 'hours_until': 20}), 0)
        self.assertEqual(signals.peak_points({'state': 'none'}), 0)

    def test_universe_drops_stablecoins_and_thin_coins(self):
        u = build_universe(fakes.snapshot(), Settings())
        self.assertNotIn('USDC-USD', set(u['Product']))
        self.assertNotIn('TINY-USD', set(u['Product']))
        self.assertEqual(set(u['Product']), set(fakes.COINS))
        self.assertTrue(u['Pre_Score'].is_monotonic_decreasing)
        self.assertIn('USDC-USD', set(build_universe(fakes.snapshot(), Settings(include_stablecoins=True))['Product']))

    def test_gainers_rank_by_change(self):
        rows = pd.DataFrame({'Product': ['A-USD', 'B-USD', 'C-USD'], 'Change_4h': [0.01, 0.09, 0.04]})
        g = gainers(rows, 'Change_4h', 10, 0.02)
        self.assertEqual(list(g['Product']), ['B-USD', 'C-USD'])
        self.assertEqual(list(g['Rank']), [1, 2])

    def test_daily_profile_skips_today(self):
        h = to_ohlcv(fakes.hourly_candles('SOL-USD', **fakes.COINS['SOL-USD']))
        prof = daytrade.daily_profile(daily_bars(h))
        self.assertLessEqual(prof['Profile_Days'], 29)
        self.assertTrue(prof['Runup_P50'] <= prof['Runup_P70'] <= prof['Runup_P85'] <= prof['Runup_P95'])
        self.assertTrue(prof['Dip_P40'] <= prof['Dip_P75'] <= prof['Dip_P90'])

    def test_plan_levels_are_ordered(self):
        row = {'Close': 100.0, 'Runup_P50': 0.03, 'Runup_P70': 0.05, 'Runup_P85': 0.08, 'Runup_P95': 0.12,
               'Dip_P40': 0.01, 'Dip_P75': 0.03, 'Dip_P90': 0.05, 'ADR_Pct': 0.06, 'Collapse_Risk': 'Low',
               'Day_Trade_Score': 70, 'Daily_Trend': 'Bullish'}
        p = daytrade.plan(row)
        self.assertTrue(p['Stop_Exit'] < p['Add_Price'] < p['Buy_Start'] < p['Sell_Target_1'] < p['Sell_Target_2']
                        < p['Sell_Target_3'] < p['Sell_Target_4'])
        self.assertIn(p['Entry_Style'], ('Full size', 'Scale in'))

    def test_score_warnings_for_thin_book_and_btc_selloff(self):
        row = {'Product': 'PEPE-USD', 'Runup_P70': 0.12, 'RVOL': 5, 'Change_4h': 0.06, 'Setup_Score': 40,
               'Side': 'Long', 'Peak_Status': {'state': 'in', 'hours_left': 2}, 'Spread_Pct': 0.8,
               'Bid_Depth_2pct': 5000, 'Ask_Depth_2pct': 4000, 'Change_24h': 0.30, 'ADR_Pct': 0.08}
        out = daytrade.score(row, Settings(), {'BTC_Change_24h': -0.07})
        text = ' '.join(out['Warnings'])
        for w in ('Thin book', 'Wide spread', 'BTC is down', 'pump-and-fade'):
            self.assertIn(w, text)
        self.assertEqual(out['Collapse_Risk'], 'High')
        self.assertEqual(out['DT_Peak'], 15)

    def test_day_segments_wrap_midnight_and_week(self):
        sunday = pd.Timestamp('2026-10-25').date()
        self.assertEqual(daytrade.day_segments([(165, 5)], sunday), [(21, 24)])
        monday = pd.Timestamp('2026-10-26').date()
        self.assertEqual(daytrade.day_segments([(165, 5)], monday), [(0, 2)])
        self.assertEqual(daytrade.day_segments([(2, 3), (4, 2)], monday), [(2, 6)])


class RunTest(unittest.TestCase):
    """One full run on the made-up market, shared by the checks below."""

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.paths = Paths(Path(cls.tmp.name))
        cls.provider = fakes.FakeProvider()
        cls.result = run(['ETH-USD'], Settings(), cls.paths, cls.provider, NOW)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def test_run_writes_every_output(self):
        self.assertFalse(self.result.failed)
        self.assertEqual(len(self.result.results), len(fakes.COINS))
        rep = self.paths.reports
        for name in ['cip_report.html', 'cip_report.inc.html', 'cip_daytrade_top10.csv', 'cip_candidates.csv',
                     'cip_gainers_1h.inc.html', 'cip_gainers_4h.inc.html', 'cip_gainers_24h.inc.html',
                     'cip_gainers_24h.csv', 'cip_peak_hours.inc.html', 'cip_peak_hours.csv', 'cip_market.json']:
            self.assertTrue((rep / name).is_file(), name)
        self.assertTrue((self.paths.css / 'oca_cip.css').is_file())
        self.assertTrue((self.paths.watchlists / 'cip_daytrade_top10.txt').read_text().startswith(
            '# NAME:CIP Day Trade Top 10 2026-10-21'))
        self.assertTrue(list(rep.glob('archive/cip_report_*.html')))

    def test_run_market_state_and_peak_hours(self):
        market = json.loads((self.paths.reports / 'cip_market.json').read_text())
        self.assertEqual(market['Session'], 'EU/US overlap')
        self.assertEqual(market['Fear_Greed']['value'], 64)
        self.assertEqual((market['Trading_Day'], market['Flatten_Time']), ('2026-10-21', '23:55'))
        self.assertEqual(market['Market_Peak_Status']['state'], 'in')
        html = (self.paths.reports / 'cip_peak_hours.inc.html').read_text()
        self.assertIn('class="oca-now"', html)
        self.assertIn('oca-heat', html)

    def test_run_daytrade_list(self):
        dt = pd.read_csv(self.paths.reports / 'cip_daytrade_top10.csv')
        self.assertTrue(len(dt) == len(self.result.daytrade) >= 1)
        self.assertEqual(list(dt['DT_Rank']), list(range(1, len(dt) + 1)))
        self.assertTrue(dt['Day_Trade_Score'].is_monotonic_decreasing)
        self.assertTrue((dt['Stop_Exit'] < dt['Buy_Start']).all() and (dt['Buy_Start'] < dt['Sell_Target_1']).all())
        self.assertLessEqual(set(dt['Peak_State']), {'in', 'next', 'none'})
        self.assertTrue(self.provider.market.book_calls)
        pepe = [r for r in self.result.daytrade if r['Product'] == 'PEPE-USD']
        if pepe:
            self.assertTrue(any('Thin book' in w for w in pepe[0]['Warnings']))
        self.assertIn('oca-dt', (self.paths.reports / 'cip_report.inc.html').read_text())

    def test_run_summary_and_24h_levels(self):
        blocks = pd.read_csv(self.paths.reports / 'cip_daytrade_levels_24h.csv')
        names = [b[0] for b in daytrade.BLOCKS]
        self.assertEqual(set(blocks['Block']), set(names))
        self.assertEqual(len(blocks), len(names) * len(self.result.daytrade))
        full = blocks.dropna(subset=['Buy'])
        self.assertTrue(len(full) and ((full['Stop'] < full['Buy']) & (full['Buy'] < full['Sell_1'])
                                       & (full['Sell_1'] < full['Sell_2'])).all())
        covered = sorted((a, b) for _, a, b in daytrade.BLOCKS)
        self.assertEqual((covered[0][0], covered[-1][1]), (0, 24))
        self.assertTrue(all(covered[i][1] == covered[i + 1][0] for i in range(len(covered) - 1)))
        html = (self.paths.reports / 'cip_report.inc.html').read_text()
        for part in ('class="oca-tl"', 'oca-lv', 'class="oca-pc"'):
            self.assertIn(part, html)
        first = self.result.daytrade[0]['Product']
        self.assertIn('id="oca-dt-%s"' % first, html)
        self.assertIn('href="#oca-dt-%s"' % first, html)
        cols = pd.read_csv(self.paths.reports / 'cip_candidates.csv').columns
        self.assertNotIn('cip_daytrade_levels_24h', cols)
        self.assertNotIn('_blocks', cols)

    def test_run_gainers(self):
        g24 = pd.read_csv(self.paths.reports / 'cip_gainers_24h.csv')
        self.assertNotIn('TINY-USD', set(g24['Product']))
        self.assertTrue(g24['Change'].is_monotonic_decreasing)
        g4 = pd.read_csv(self.paths.reports / 'cip_gainers_4h.csv')
        self.assertTrue('PEPE-USD' in set(g4['Product']) or 'SOL-USD' in set(g4['Product']))


class RunVariantsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_run_skips_a_failed_coin(self):
        result = run([], Settings(), Paths(self.root), fakes.FakeProvider(fail=['DOGE-USD']), NOW)
        self.assertIn('DOGE-USD', result.failed)
        self.assertEqual(len(result.results), len(fakes.COINS) - 1)

    def test_weekend_run_halves_size(self):
        sat = pd.Timestamp('2026-10-24 15:00', tz='UTC')
        result = run([], Settings(), Paths(self.root), fakes.FakeProvider(), sat)
        self.assertTrue(result.daytrade and all(r['Weekend'] and r['Size_Factor'] == 0.5 for r in result.daytrade))
        self.assertTrue(any('Weekend' in rule for rule in result.daytrade[0]['Exit_Rules']))

    def test_cli_exit_codes(self):
        d = str(self.root)
        self.assertEqual(cli.main(['--data-dir', d, 'BTC USD']), cli.EXIT_USAGE)
        self.assertEqual(cli.main(['--data-dir', d, '--flatten-time', '25:00']), cli.EXIT_USAGE)
        self.assertEqual(cli.main(['--data-dir', d, '--log-level', 'WARNING'], provider=fakes.FakeProvider(),
                                  now=NOW), cli.EXIT_OK)
        self.assertEqual(cli.main(['--data-dir', d, '--log-level', 'WARNING'],
                                  provider=fakes.FakeProvider(fail=['SOL-USD']), now=NOW), cli.EXIT_PARTIAL)


if __name__ == '__main__':
    unittest.main()
