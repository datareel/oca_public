# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""peak_overlays (11/25, OSA's session overlays): layers of risk keys over the settings, never live; the layer of
the hour from the CIP market profile (oca_prod trader_safety_test's peak overlay cases)."""

import json
import math
import tempfile
import unittest
from pathlib import Path

from oca_trader.peak_layer import peak_activity, peak_layer_for
from oca_trader.settings import TradeConfigError, TradeSettings


class PeakOverlaysTest(unittest.TestCase):
    def test_refused(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / 'trade_settings.json'
            for bad in ({'night': {}}, {'peak': {'maker_fee_pct': 0.1}}, {'peak': {'live_max_risk_per_trade': 1}},
                        [1], {'peak': [1]}):
                f.write_text(json.dumps({'peak_overlays': bad}))
                with self.assertRaises(TradeConfigError):
                    TradeSettings.load(f)

    def test_layers(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / 'trade_settings.json'
            (Path(d) / 'trade_settings_winter.json').write_text(json.dumps({'max_risk_per_trade': 100,
                                                                             'max_open_positions': 2}))
            f.write_text(json.dumps({'max_risk_per_trade': 400, 'max_orders_per_day': 9, 'peak_overlays': {
                'peak': {}, 'off_peak': {'max_risk_per_trade': 25, 'max_spread_pct': 0.3},
                'weekend': {'max_open_positions': 1}}}))
            w = TradeSettings.load(f, 'winter')
            op, pk, sh = w.with_peak_layer('off_peak'), w.with_peak_layer('peak'), w.with_peak_layer('shoulder')
            self.assertEqual((op.max_risk_per_trade, op.max_spread_pct, op.max_open_positions, op.max_orders_per_day,
                              op.peak_layer, op.overlay), (25, 0.3, 2, 9, 'off_peak', 'trade_settings_winter.json'))
            self.assertEqual((pk.max_risk_per_trade, pk.peak_layer, sh.max_risk_per_trade, sh.peak_layer),
                             (100, 'peak', 100, ''))
            we = op.with_peak_layer('weekend')       # a layer starts from the settings without a layer
            self.assertEqual((we.max_risk_per_trade, we.max_open_positions), (100, 1))
            live = w.for_mode('live')
            self.assertEqual((live.peak_overlays, live.with_peak_layer('off_peak').peak_layer), ({}, ''))
            self.assertEqual(TradeSettings().peak_overlays, {})
            self.assertNotIn('peak_overlays', TradeSettings.__dataclass_fields__)   # not in the settings catalog

    def test_layer_for(self):
        act = [0.5] * 168
        act[9], act[10], act[11] = 1.3, 2.0, 1.2          # Monday 09:00-12:00 ET
        self.assertEqual([peak_layer_for(act, h, False) for h in (10, 11, 8, 12, 13, 7)],
                         ['peak', 'peak', 'shoulder', 'shoulder', 'off_peak', 'off_peak'])
        self.assertEqual((peak_layer_for(act, 5 * 24 + 10, True), peak_layer_for(act, 5 * 24 + 10, False),
                          peak_layer_for(act, 4 * 24 + 10, True)), ('weekend', 'off_peak', 'off_peak'))
        self.assertEqual((peak_layer_for([], 10, False), peak_layer_for([0.5] * 168, 10, False)), ('', ''))

    def test_activity(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / 'cip_peak_hours.csv'
            f.write_text('how,day,hour,label,activity\n10,Mon,10,Mon 10:00,1.8\nbad,x,x,x,x\n'
                         '11,Mon,11,"Mon, 11:00",0.4\n')
            pa = peak_activity(f)
            self.assertEqual((len(pa), pa[10], pa[11]), (168, 1.8, 0.4))
            self.assertTrue(math.isnan(pa[12]))
            self.assertEqual(peak_activity(Path(d) / 'none.csv'), [])


if __name__ == '__main__':
    unittest.main()
