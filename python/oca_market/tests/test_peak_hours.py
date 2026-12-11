# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The open_crypto peak-hour and session cases, unchanged (the port must give the same answers)."""

import unittest

import numpy as np
import pandas as pd

from oca_market import peak_hours, sessions


def hourly_candles(days=28, busy_hours=(10, 11), busy_days=range(5), end='2026-10-19 04:00', product='BTC-USD'):
    """Made-up hourly bars: US Eastern busy_hours on busy_days get 5x volume and 3x range."""
    idx = pd.date_range(end=pd.Timestamp(end, tz='UTC'), periods=days * 24, freq='h')
    local = idx.tz_convert('America/New_York')
    busy = np.isin(local.hour, busy_hours) & np.isin(local.dayofweek, list(busy_days))
    vol = np.where(busy, 500.0, 100.0)
    rng = np.where(busy, 3.0, 1.0)
    open_ = np.full(len(idx), 100.0)
    return pd.DataFrame({'product_id': product, 'start': idx, 'open': open_, 'high': open_ + rng,
                         'low': open_ - rng / 2, 'close': open_ + rng / 4, 'volume': vol})


class SessionsTest(unittest.TestCase):
    def test_primary_session(self):
        for utc, expected in [('2026-10-21 14:00', 'EU/US overlap'), ('2026-10-21 17:00', 'US'),
                              ('2026-10-21 08:00', 'Europe'), ('2026-10-22 02:00', 'Asia'),
                              ('2026-10-21 22:00', 'US evening'), ('2026-10-24 15:00', 'Weekend')]:
            self.assertEqual(sessions.primary_session(pd.Timestamp(utc, tz='UTC')), expected, utc)

    def test_hour_of_week_and_label(self):
        self.assertEqual(sessions.hour_of_week(pd.Timestamp('2026-10-19 04:00', tz='UTC')), 0)
        self.assertEqual(sessions.how_label(0), 'Mon 00:00')
        self.assertEqual(sessions.how_label(167), 'Sun 23:00')


class PeakHoursTest(unittest.TestCase):
    def test_profile_finds_busy_hours(self):
        prof = peak_hours.build_profile(hourly_candles(), smooth=1)
        self.assertEqual(len(prof), 168)
        self.assertEqual(prof['n'].sum(), 28 * 24)
        busy = prof[(prof['hour'].isin([10, 11])) & (prof['how'] < 120)]
        quiet = prof[~prof.index.isin(busy.index)]
        self.assertGreater(busy['vol_index'].min(), 3)
        self.assertLess(quiet['vol_index'].max(), 1)
        self.assertGreater(busy['activity'].min(), quiet['activity'].max())

    def test_peak_windows_and_status(self):
        w = peak_hours.peak_windows(peak_hours.build_profile(hourly_candles(), smooth=1))
        self.assertEqual(len(w), 5)
        self.assertEqual(set(w['hours']), {2})
        self.assertEqual(set(w['start']), {'%s 10:00' % d for d in ['Mon', 'Tue', 'Wed', 'Thu', 'Fri']})
        inside = peak_hours.window_status(w, pd.Timestamp('2026-10-21 14:30', tz='UTC'))
        self.assertEqual((inside['state'], inside['hours_left']), ('in', 2))
        before = peak_hours.window_status(w, pd.Timestamp('2026-10-21 12:00', tz='UTC'))
        self.assertEqual((before['state'], before['hours_until']), ('next', 2))
        weekend = peak_hours.window_status(w, pd.Timestamp('2026-10-24 16:00', tz='UTC'))
        self.assertEqual((weekend['window']['start'], weekend['hours_until']), ('Mon 10:00', 46))

    def test_peak_window_wraps_the_week(self):
        c = hourly_candles(busy_hours=(23, 0), busy_days=[6, 0])
        local = pd.to_datetime(c['start']).dt.tz_convert('America/New_York')
        keep = ~(((local.dt.dayofweek == 6) & (local.dt.hour == 0)) |
                 ((local.dt.dayofweek == 0) & (local.dt.hour == 23)))
        c.loc[~keep, 'volume'] = 100.0
        c.loc[~keep, 'high'] = 101.0
        c.loc[~keep, 'low'] = 99.5
        w = peak_hours.peak_windows(peak_hours.build_profile(c, smooth=1))
        self.assertEqual(len(w), 1)
        self.assertEqual((w.iloc[0]['start'], w.iloc[0]['end'], w.iloc[0]['hours']), ('Sun 23:00', 'Mon 01:00', 2))

    def test_market_profile_heatmap_and_hour_of_day(self):
        a = peak_hours.build_profile(hourly_candles(busy_hours=(10,)))
        b = peak_hours.build_profile(hourly_candles(busy_hours=(10,), product='ETH-USD'))
        m = peak_hours.market_profile([a, b])
        self.assertEqual(m['n'].sum(), 2 * 28 * 24)
        grid = peak_hours.heatmap(m)
        self.assertEqual(grid.shape, (7, 24))
        self.assertEqual(grid.loc['Wed', '10'], grid.loc['Wed'].max())
        hod = peak_hours.hour_of_day(m)
        self.assertEqual(hod.loc[10, 'activity'], hod['activity'].max())

    def test_empty_profile(self):
        prof = peak_hours.build_profile(pd.DataFrame(columns=['start', 'open', 'high', 'low', 'close', 'volume']))
        self.assertEqual((len(prof), prof['n'].sum()), (168, 0))
        self.assertTrue(peak_hours.peak_windows(prof).empty)
        self.assertEqual(peak_hours.window_status(peak_hours.peak_windows(prof), pd.Timestamp.now(tz='UTC')),
                         {'state': 'none'})


if __name__ == '__main__':
    unittest.main()
