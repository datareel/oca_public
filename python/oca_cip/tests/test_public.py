# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""open_crypto's public CIP page tests as unittest. Public CIP pages (oca_cip/public.py): OCA's own analysis only, never a price, change, volume or vendor value."""
import datetime
import json
import re

import tempfile
import unittest
from pathlib import Path
from unittest import mock

import pandas as pd

from oca_cip import public

PICK = {'DT_Rank': 1, 'Trading_Day': '2026-11-04', 'Product': 'ABC-USD', 'Symbol': 'ABC', 'Name': 'Abc Coin',
        'Day_Trade_Score': 63.4, 'Collapse_Risk': 'Low', 'Reference_Price': 0.21377, 'Entry_Style': 'Scale in',
        'Entry_Style_Note': 'buy a third at 0.2101', 'Buy_Start': 0.21007, 'Add_Price': 0.20511, 'Stop_Exit': 0.19323,
        'Average_Entry': 0.20759, 'Sell_Target_1': 0.21809, 'Sell_Target_2': 0.22855, 'Sell_Target_3': 0.23877,
        'Sell_Target_4': 0.25811, 'Gain_To_Peak_Pct': 0.2287, 'Risk_From_Average_Pct': 0.069, 'Reward_Risk': 1.9,
        'Warnings': 'Overbought (RSI 81): take profits early; Thin book: limit orders only',
        'Entry_Window': 'Wed 03:00 - 06:00 ET (in 2h)', 'Peak_State': 'next', 'Peak_Hours_Until': 2,
        'Peak_Start_How': 51, 'Peak_End_How': 54, 'Weekend': False, 'Size_Factor': 1.0, 'Close': 0.21377,
        'Change_1h': 0.0123, 'Change_4h': 0.0567, 'Change_24h': 0.1834, 'RVOL': 7.7, 'Quote_Volume_24h': 41234567.0,
        'RSI_14': 81.2, 'Spread_Pct': 0.11, 'Reasons': 'up 18.3% on 7.7x volume'}
CAND = {'Product': 'ABC-USD', 'CIP_Score': 72.0, 'Action': 'LONG WATCH', 'Direction': 'BUY', 'Close': 0.21377,
        'Change_24h': 0.1834, 'RVOL': 7.7, 'RSI_14': 81.2, 'Entry': 0.21007, 'Stop': 0.19323, 'Target_1': 0.21809,
        'Activity_Score': 44, 'Setup_Score': 28, 'Peak_Text': 'Wed 03:00 - 06:00', 'Daily_Trend': 'Bullish',
        'Quote_Volume_24h': 41234567.0, 'Name': 'Abc Coin', 'High_24h': 0.22471}
BLOCK = {'DT_Rank': 1, 'Trading_Day': '2026-11-04', 'Product': 'ABC-USD', 'Block': 'Asia', 'Start': 0, 'End': 4,
         'In_Peak': True, 'Buy': 0.20877, 'Stop': 0.19981, 'Sell_1': 0.21645, 'Sell_2': 0.22713, 'Dip_P40': 0.0128,
         'Dip_P90': 0.0527, 'Runup_P50': 0.0248, 'Runup_P80': 0.074, 'Block_Days': 21}
GAINER = {'Rank': 1, 'Product': 'ABC-USD', 'Symbol': 'ABC', 'Name': 'Abc Coin', 'Change': 0.1834, 'Price': 0.21377,
          'Quote_Volume_24h': 41234567.0, 'RVOL': 7.7, 'Session': 'Asia'}
VENDOR_TEXT = ('0.2138', '0.21377', '0.2101', '0.21007', '0.1932', '0.2181', '0.2581', '0.2247', '18.3', '7.7', '81',
               '41,234,567', '41.23', 'Fear', 'BTC', 'CoinGecko', 'Overbought')


def visible(html: str) -> str:
    """The text a visitor can read: tag text plus title / aria-label attributes (not svg coordinates)."""
    html = re.sub(r'<script.*?</script>', '', html, flags=re.S)
    attrs = ' '.join(re.findall(r'(?:title|aria-label|alt)="([^"]*)"', html))
    return re.sub(r'<[^>]+>', ' ', html) + ' ' + attrs


def write(tmp_path):
    rep = tmp_path / 'reports'
    rep.mkdir()
    pd.DataFrame([PICK]).to_csv(rep / 'cip_daytrade_top10.csv', index=False)
    pd.DataFrame([CAND]).to_csv(rep / 'cip_candidates.csv', index=False)
    pd.DataFrame([BLOCK]).to_csv(rep / 'cip_daytrade_levels_24h.csv', index=False)
    pd.DataFrame([GAINER]).to_csv(rep / 'cip_gainers_1h.csv', index=False)
    (rep / 'cip_market.json').write_text(json.dumps({'Session': 'Asia', 'BTC_Price': 104321.5, 'BTC_Change_24h': 0.021,
                                                     'Fear_Greed': {'value': 61, 'label': 'Greed'},
                                                     'Market_Peak': 'Wed 08:00 - 13:00 ET'}))
    (rep / 'cip_report.inc.html').write_text('<h2 style="m">Market peak hours (US Eastern)</h2><div class="heat" '
                                             'title="Wed 08:00 ET: 1.31x an average hour">1.3</div>'
                                             '<h2>Every analyzed coin</h2>')
    return rep


class PublicTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)

    def tearDown(self):
        self.tmp.cleanup()

    def test_report_gainers_market(self):
        rep = write(self.root)
        now = datetime.datetime(2026, 11, 4, 1, 30).astimezone()
        done = public.write_all(rep, now, '2026-11-04 01:30:00')
        self.assertEqual(set(done), {'market', 'report', 'gainers-1h'})
        report = (rep / 'cip_report_public.inc.html').read_text()
        gainers = (rep / 'cip_gainers_1h_public.inc.html').read_text()
        market = json.loads((rep / 'cip_market_public.json').read_text())
        for part in ('ABC-USD', 'Every analyzed coin', 'Collapse risk low', '-8.0%', '1.31x an average hour',
                     'Thin book', '>72<'):
            self.assertIn(part, report)
        self.assertIn('ABC-USD', gainers)
        self.assertIn('>63<', gainers)
        for html in (report, gainers):
            for text in VENDOR_TEXT:
                self.assertNotIn(text, visible(html), text)
        self.assertEqual(set(market), {'Session', 'Market_Peak'})
        self.assertEqual(public.write_all(rep, now), [])

    def test_pandas_timestamp_clock(self):
        # the CIP run passes its pandas clock; pandas 3 refuses Timestamp.astimezone() without a zone
        rep = write(self.root)
        done = public.write_all(rep, pd.Timestamp('2026-11-04 01:30', tz='America/New_York'), 'x')
        self.assertIn('report', done)

    def test_leak_skips_the_copy(self):
        rep = write(self.root)
        with mock.patch.object(public, 'render_gainers', lambda *a: '<p>0.2138</p>'):
            public.write_all(rep, datetime.datetime(2026, 11, 4, 1, 30).astimezone())
        self.assertFalse((rep / 'cip_gainers_1h_public.inc.html').exists())


if __name__ == '__main__':
    unittest.main()
