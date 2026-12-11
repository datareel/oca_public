# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# gen_clock_cases.py: writes clock_cases.txt, the golden cases of oca_clock.h, from the Python clock (the reference).
# Run from the Python checkout's python/ folder (open_crypto today, oca_public later):
#   python3 <oca_prod>/cpp/oca_common/gen_clock_cases.py > <oca_prod>/cpp/oca_common/clock_cases.txt
import sys, random
sys.path[:0] = ['get_market_data/oca_market', 'oca_cip']
import pandas as pd
from oca_market import sessions
from oca_cip import daytrade
rnd = random.Random(20261118)
ts = []
# every DST edge 2007..2040, +-2 h in 15 min steps, and random instants
for y in range(2007, 2041):
    for m, n in ((3, 2), (11, 1)):
        first = pd.Timestamp(y, m, 1)
        sundays = [d for d in pd.date_range(first, periods=14) if d.dayofweek == 6]
        edge = pd.Timestamp(sundays[n - 1].date()).tz_localize('UTC') + pd.Timedelta(hours=7 if m == 3 else 6)
        for k in range(-8, 9):
            ts.append(int((edge + pd.Timedelta(minutes=15 * k)).timestamp()))
for _ in range(3000):
    ts.append(rnd.randrange(1167609600, 2240611200))
# around midnight and the flatten, every weekday
base = int(pd.Timestamp('2026-11-16 04:00', tz='UTC').timestamp())
for d in range(9):
    for k in range(-30, 30):
        ts.append(base + d * 86400 + 60 * k)
        ts.append(base + d * 86400 - 5 * 60 + 60 * k)
print('# utc et_iso trading_day label weekend hour_of_week primary_session (open_crypto Python, generated)')
for t in ts:
    local = sessions.to_local(pd.Timestamp(t, unit='s'))
    day, label, wk = daytrade.trading_day(local, '23:55')
    print(t, local.isoformat(), day.isoformat(), label, int(wk), sessions.hour_of_week(pd.Timestamp(t, unit='s')),
          sessions.primary_session(pd.Timestamp(t, unit='s')).replace(' ', '_'))
