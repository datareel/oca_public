# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Shared day-rule cases (oca_prod's C++ clock test uses the same table)."""

import datetime
import unittest

from oca_common import clock

UTC = datetime.timezone.utc
D = datetime.date

# (UTC moment, flatten, expected plan day, label, weekend)
PLAN_CASES = [
    (datetime.datetime(2026, 11, 18, 12, 0, tzinfo=UTC), '23:55', D(2026, 11, 18), 'today', False),
    # 23:54 ET Wed = 04:54 UTC Thu
    (datetime.datetime(2026, 11, 19, 4, 54, tzinfo=UTC), '23:55', D(2026, 11, 18), 'today', False),
    # 23:55 ET Wed -> tomorrow
    (datetime.datetime(2026, 11, 19, 4, 55, tzinfo=UTC), '23:55', D(2026, 11, 19), 'tomorrow', False),
    # Friday after the flatten -> Saturday, a weekend
    (datetime.datetime(2026, 11, 21, 4, 56, tzinfo=UTC), '23:55', D(2026, 11, 21), 'tomorrow', True),
    # summer (EDT, UTC-4): 23:30 ET 7/1 = 03:30 UTC 7/2, flatten 23:00
    (datetime.datetime(2026, 7, 2, 3, 30, tzinfo=UTC), '23:00', D(2026, 7, 2), 'tomorrow', False),
]


class ClockTest(unittest.TestCase):
    def test_plan_day(self):
        for when, flatten, day, label, weekend in PLAN_CASES:
            with self.subTest(when=when):
                self.assertEqual(clock.plan_day(when, flatten), (day, label, weekend))

    def test_oca_day_is_et(self):
        self.assertEqual(clock.oca_day(datetime.datetime(2026, 11, 19, 3, 0, tzinfo=UTC)), D(2026, 11, 18))
        # naive = UTC
        self.assertEqual(clock.oca_day(datetime.datetime(2026, 11, 19, 6, 0)), D(2026, 11, 19))

    def test_day_bounds_dst(self):
        for day, hours in ((D(2026, 11, 18), 24), (D(2026, 11, 1), 25), (D(2026, 3, 8), 23)):
            start, end = clock.day_bounds(day)
            self.assertEqual((end - start).total_seconds(), hours * 3600, day)

    def test_flatten_at(self):
        f = clock.flatten_at(D(2026, 11, 18))
        self.assertEqual((f.hour, f.minute), (23, 55))
        self.assertEqual(f.astimezone(UTC), datetime.datetime(2026, 11, 19, 4, 55, tzinfo=UTC))

    def test_bad_time(self):
        for bad in ('2355', '24:00', '12:60', ''):
            with self.assertRaises(ValueError):
                clock.parse_hhmm(bad)

    def test_stamp(self):
        self.assertEqual(clock.stamp(datetime.datetime(2026, 11, 19, 2, 0, 5, 123, tzinfo=UTC)),
                         '2026-11-18T21:00:05-05:00')


if __name__ == '__main__':
    unittest.main()
