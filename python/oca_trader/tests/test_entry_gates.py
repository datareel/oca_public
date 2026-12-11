# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import json
import tempfile
import unittest
from pathlib import Path

import pandas as pd

from oca_trader import entry_gates as G
from oca_trader.settings import TradeConfigError, TradeSettings


def frame(step, n=36):
    idx = pd.date_range('2026-11-19 10:00', periods=n, freq='5min', tz='America/New_York')
    c = [100 + step * i for i in range(n)]
    return pd.DataFrame({'Open': c, 'High': [x + 0.2 for x in c], 'Low': [x - 0.2 for x in c], 'Close': c,
                         'Volume': [10.0] * n}, index=idx)


class GateTest(unittest.TestCase):
    def test_downtrend_flags_only_the_fall(self):
        f = G.downtrend(frame(-0.5))
        self.assertIsNotNone(f)
        self.assertEqual(f['sar'], 'down')
        self.assertIn('under VWAP', f['reason'])
        self.assertIsNone(G.downtrend(frame(0.5)))
        self.assertIsNone(G.downtrend(frame(-0.5, n=10)))          # too few bars: no call

    def test_market_character(self):
        calm = frame(0.0)
        calm['Open'] = calm['Close'] - 0.01
        self.assertEqual(G.market_character(calm), 'bot')
        crash = frame(-0.5)
        crash['Open'] = crash['Close'] + 0.4
        crash.loc[crash.index[-3:], 'Volume'] = 60.0
        self.assertEqual(G.market_character(crash), 'panic')
        rally = frame(0.5)
        rally['Open'] = rally['Close'] - 0.4
        rally.loc[rally.index[-3:], 'Volume'] = 60.0
        self.assertEqual(G.market_character(rally), 'fomo')
        self.assertIsNone(G.market_character(frame(0.5, n=8)))
        self.assertEqual(G.market_character(frame(0.5)), 'normal')

    def test_breaking_news(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / 'breaking.json'
            items = [{'id': '1', 'tone': 'bearish', 'products': ['AAA-USD'], 'market_wide': False, 'title': 'AAA hacked',
                      'source': 's', 'time': 't1'},
                     {'id': '2', 'tone': 'bullish', 'products': ['BBB-USD'], 'market_wide': False, 'title': 'BBB up'},
                     {'id': '3', 'tone': 'bearish', 'products': [], 'market_wide': True, 'title': 'Crypto crashes',
                      'source': 'x', 'time': 't3'}]
            f.write_text(json.dumps({'items': items}))
            self.assertEqual(G.breaking_news(f, 'BBB-USD')['reason'], 'breaking market news: Crypto crashes (x)')
            f.write_text(json.dumps({'items': items[:2]}))
            n = G.breaking_news(f, 'AAA-USD')
            self.assertEqual((n['market_wide'], n['reason']), (False, 'breaking news on the coin: AAA hacked (s)'))
            self.assertIsNone(G.breaking_news(f, 'BBB-USD'))
            self.assertIsNone(G.breaking_news(Path(d) / 'missing.json', 'AAA-USD'))
        self.assertEqual(TradeSettings().news_gate, 'record')

    def test_bear_regime(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / 'regime.json'
            f.write_text(json.dumps({'state': 'bear', 'computed_state': 'bear', 'drawdown_pct': 37.46}))
            r = G.bear_regime(f)
            self.assertEqual((r['state'], r['drawdown_pct']), ('bear', 37.46))
            self.assertIn('37.5% under', r['reason'])
            f.write_text(json.dumps({'state': 'winter', 'drawdown_pct': 51.68}))
            w = G.bear_regime(f)
            self.assertEqual(w['state'], 'winter')
            self.assertTrue(w['reason'].startswith('crypto winter: BTC 51.7% under'))
            f.write_text(json.dumps({'state': 'correction', 'computed_state': 'bear', 'override': 'correction'}))
            self.assertIsNone(G.bear_regime(f))           # the state (the override when set) decides
            f.write_text('not json')
            self.assertIsNone(G.bear_regime(f))
            self.assertIsNone(G.bear_regime(Path(d) / 'missing.json'))
            self.assertIsNone(G.bear_regime(None))

    def test_regime_setting(self):
        self.assertEqual(TradeSettings().regime_gate, 'record')
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / 'ts.json'
            f.write_text(json.dumps({'regime_gate': 'maybe'}))
            with self.assertRaises(TradeConfigError):
                TradeSettings.load(f)
            f.write_text(json.dumps({'regime_gate': 'block'}))
            s = TradeSettings.load(f)
            self.assertEqual(s.regime_gate, 'block')
            self.assertEqual(s.live_settings().regime_gate, 'record')     # live keeps the default

    def test_regime_overlay(self):
        with tempfile.TemporaryDirectory() as d:
            base = Path(d) / 'trade_settings.json'
            base.write_text(json.dumps({'max_risk_per_trade': 400, 'maker_fee_pct': 0.4}))
            (Path(d) / 'trade_settings_winter.json').write_text(json.dumps({'max_risk_per_trade': 100,
                                                                             'max_orders_per_day': 4}))
            s = TradeSettings.load(base, 'winter')
            self.assertEqual((s.max_risk_per_trade, s.max_orders_per_day, s.maker_fee_pct), (100, 4, 0.4))
            self.assertEqual(s.overlay, 'trade_settings_winter.json')
            self.assertEqual(TradeSettings.load(base, 'bull').overlay, '')          # no file for that state
            self.assertEqual(TradeSettings.load(base).max_risk_per_trade, 400)
            live = s.live_settings()
            self.assertEqual((live.overlay, live.max_orders_per_day), ('', TradeSettings().live_max_orders_per_day))
            (Path(d) / 'trade_settings_bear.json').write_text(json.dumps({'maker_fee_pct': 0.1}))
            with self.assertRaises(TradeConfigError):
                TradeSettings.load(base, 'bear')                                   # risk keys only

    def test_max_losses_per_day(self):
        with tempfile.TemporaryDirectory() as d:
            f = Path(d) / 'ts.json'
            f.write_text(json.dumps({'max_losses_per_day': -1}))
            with self.assertRaises(TradeConfigError):
                TradeSettings.load(f)
            f.write_text(json.dumps({'max_losses_per_day': 2}))
            s = TradeSettings.load(f)
            self.assertEqual((s.max_losses_per_day, s.live_settings().max_losses_per_day), (2, 0))

    def test_setting(self):
        self.assertEqual(TradeSettings().downtrend_gate, 'record')
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / 's.json'
            p.write_text(json.dumps({'downtrend_gate': 'maybe'}))
            with self.assertRaises(TradeConfigError):
                TradeSettings.load(p)
        # live never takes it from the file (a risk key): the code default, record
        s = TradeSettings(downtrend_gate='off')
        self.assertEqual(s.live_settings().downtrend_gate, 'record')

    def test_study(self):
        recs = [
            {'time': '2026-11-19T00:01:00', 'event': 'start_of_day', 'cash': 1000},
            {'time': '2026-11-19T10:00:00', 'event': 'gate_flag', 'product': 'A-USD', 'gate': 'downtrend'},
        ]
        for pid, buy, sell in (('A-USD', 10.0, 9.0), ('B-USD', 10.0, 11.0)):
            for side, cid, px in (('BUY', pid + 'b', buy), ('SELL', pid + 's', sell)):
                recs.append({'time': '2026-11-19T11:00:00', 'event': 'placed', 'intent': {
                    'product': pid, 'leg': 'b1' if side == 'BUY' else 'fl', 'side': side, 'order_type': 'LIMIT',
                    'base_size': 1, 'client_order_id': cid, 'limit_price': px, 'stop_price': None,
                    'purpose': 'entry' if side == 'BUY' else 'flatten'}})
                recs.append({'time': '2026-11-19T11:05:00', 'event': 'status', 'client_order_id': cid,
                             'product': pid, 'status': 'FILLED', 'filled_qty': 1, 'filled_price': px, 'fee': 0})
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / '2026-11-19.jsonl').write_text(''.join(json.dumps(r) + '\n' for r in recs))
            s = G.study(d)
        self.assertEqual((s['flagged'], s['losses'], s['net'], s['unflagged_net']), (1, 1, -1.0, 1.0))


class BacktestTest(unittest.TestCase):
    def test_flag_at_the_entry_decision(self):
        recs = [{'time': '2026-11-19T00:01:00', 'event': 'start_of_day', 'cash': 1000}]
        for pid, buy, sell in (('A-USD', 10.0, 9.0), ('B-USD', 10.0, 11.0)):
            recs.append({'time': '2026-11-19T13:00:00', 'event': 'entry_mode', 'product': pid, 'mode': 'scale_in'})
            for side, cid, px in (('BUY', pid + 'b', buy), ('SELL', pid + 's', sell)):
                recs.append({'time': '2026-11-19T13:00:00', 'event': 'placed', 'intent': {
                    'product': pid, 'leg': 'b1', 'side': side, 'order_type': 'LIMIT', 'base_size': 1,
                    'client_order_id': cid, 'limit_price': px, 'stop_price': None, 'purpose': 'entry'}})
                recs.append({'time': '2026-11-19T13:05:00', 'event': 'status', 'client_order_id': cid,
                             'product': pid, 'status': 'FILLED', 'filled_qty': 1, 'filled_price': px, 'fee': 0})

        def bars(pid, start, end):
            f = frame(-0.5 if pid == 'A-USD' else 0.5, n=60)
            f.index = pd.date_range(start - pd.Timedelta(hours=2), periods=60, freq='5min')
            return [{'start': t.tz_convert('UTC').strftime('%Y-%m-%dT%H:%M:%SZ'), 'open': r.Open, 'high': r.High,
                     'low': r.Low, 'close': r.Close, 'volume': r.Volume} for t, r in f.iterrows()]
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / '2026-11-19.jsonl').write_text(''.join(json.dumps(r) + '\n' for r in recs))
            r = G.backtest(d, bars)
        self.assertEqual([(x[1], x[2], x[3]) for x in r['rows']], [('A-USD', True, 'Loss'), ('B-USD', False, 'Win')])
        self.assertEqual((r['flagged']['net'], r['clear']['net']), (-1.0, 1.0))


if __name__ == '__main__':
    unittest.main()
