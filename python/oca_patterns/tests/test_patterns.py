# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import unittest

import numpy as np
import pandas as pd

from oca_patterns import outcome, setups, study

TZ = 'America/New_York'


def bars(closes, highs=None, lows=None, vols=None, start='2026-11-02 00:00'):
    idx = pd.date_range(pd.Timestamp(start, tz=TZ), periods=len(closes), freq='h')
    c = np.array(closes, float)
    o = np.r_[c[0], c[:-1]]
    h = np.array(highs, float) if highs is not None else np.maximum(o, c) + 0.1
    lo = np.array(lows, float) if lows is not None else np.minimum(o, c) - 0.1
    v = np.array(vols, float) if vols is not None else np.full(len(c), 100.0)
    return pd.DataFrame({'Open': o, 'High': h, 'Low': lo, 'Close': c, 'Volume': v}, index=idx)


class PatternsTest(unittest.TestCase):
    def test_flush_and_reclaim(self):
        closes = [100.0] * 20 + [97.0, 98.0, 100.5] + [101.0] * 14
        lows = [99.9] * 20 + [96.0, 97.5, 99.0] + [100.5] * 14
        df = bars(closes, lows=lows)
        found = setups.detect(df)
        kinds = [d['setup'] for d in found]
        self.assertIn('flush', kinds)
        self.assertIn('flush_reclaim', kinds)
        rec = next(d for d in found if d['setup'] == 'flush_reclaim')
        self.assertEqual((rec['entry'], rec['stop']), (100.5, 96.0))
        res = outcome.outcome(df, rec)
        self.assertAlmostEqual(res['ret_4h'], 101.0 / 100.5 - 1)
        self.assertEqual(res['first'], 'neither')

    def test_hold_and_break(self):
        closes = [100.0] * 16 + [100.05, 100.1, 100.08, 100.06, 100.6] + [100.7] * 13
        lows = [99.9] * 16 + [100.0, 100.02, 100.01, 100.0, 100.2] + [100.5] * 13
        found = setups.detect(bars(closes, lows=lows))
        self.assertIn('vwap_hold_break', [d['setup'] for d in found])

    def test_breakout_needs_volume(self):
        closes = [100.0] * 60 + [105.0] + [105.0] * 13
        quiet = setups.detect(bars(closes))
        loud = setups.detect(bars(closes, vols=[100.0] * 60 + [500.0] + [100.0] * 13))
        self.assertNotIn('range_breakout', [d['setup'] for d in quiet])
        self.assertIn('range_breakout', [d['setup'] for d in loud])

    def test_study_and_feed(self):
        closes = [100.0] * 20 + [97.0, 98.0, 100.5] + [101.0] * 14
        lows = [99.9] * 20 + [96.0, 97.5, 99.0] + [100.5] * 14
        rows = study.collect({'X-USD': bars(closes, lows=lows)})
        s = study.summarize(rows)
        self.assertEqual(s['flush_reclaim']['n'], 1)
        self.assertTrue(study.narrative(s)[0].startswith('A flush under VWAP'))
        import tempfile
        from oca_db import jsonl
        from oca_db.feeds import patterns
        with tempfile.TemporaryDirectory() as d:
            (path, n), = patterns.feed(rows, {'OCA_DATA': d})
            counts = jsonl.check(path)
            self.assertEqual(counts['PatternDetection'], len(rows))
            self.assertEqual(counts['PatternOutcome'], len(rows))


if __name__ == '__main__':
    unittest.main()
