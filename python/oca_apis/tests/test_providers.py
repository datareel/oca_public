# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import math
import unittest

from oca_apis import http, records
from oca_apis.providers import coinbase, coingecko, kraken, registry
from oca_apis.providers.base import NotProvided, ProviderError

from . import fakes

UTC = datetime.timezone.utc


class CoinbaseTest(unittest.TestCase):
    def cb(self, routes):
        return coinbase.Coinbase(get=fakes.FakeGet(routes), now=lambda: fakes.NOW)

    def test_products(self):
        rows = self.cb({'/products': fakes.CB_PRODUCTS}).products()
        self.assertEqual([r['product_id'] for r in rows], ['BTC-USD', 'ETH-USD'])  # by dollar volume, USD only
        self.assertEqual(list(rows[0]), records.PRODUCT)
        self.assertEqual(rows[1]['quote_volume_24h'], 3000 * 1000)
        self.assertTrue(rows[0]['limit_only'])
        self.assertEqual(rows[0]['timestamp_utc'], '2026-11-18T17:00:00Z')

    def test_candles_split_and_sorted(self):
        g = fakes.FakeGet({'/candles': fakes.cb_candles})
        p = coinbase.Coinbase(get=g, now=lambda: fakes.NOW)
        start = datetime.datetime(2026, 11, 1, tzinfo=UTC)
        end = start + datetime.timedelta(hours=400)
        rows = p.candles('BTC-USD', 'ONE_HOUR', start, end)
        self.assertEqual(len(rows), 400)
        self.assertEqual(len(g.calls), 2)
        self.assertEqual(rows[0]['start'], '2026-11-01T00:00:00Z')
        self.assertEqual(list(rows[0]), records.CANDLE)
        with self.assertRaises(ProviderError):
            p.candles('BTC-USD', 'TEN_HOUR', start, end)

    def test_book_and_ticker(self):
        p = self.cb({'/product_book': fakes.CB_BOOK, '/ticker': fakes.CB_TICKER})
        b = p.book('BTC-USD')
        self.assertEqual(list(b), records.BOOK)
        self.assertEqual((b['best_bid'], b['best_ask'], b['mid'], b['spread_pct']), (99.0, 101.0, 100.0, 2.0))
        self.assertEqual(b['bid_depth_2pct_usd'], 99 * 10 + 98.5 * 100)
        self.assertEqual(b['ask_depth_0.5pct_usd'], 0.0)
        t = p.ticker(['BTC-USD'])[0]
        self.assertEqual((t['price'], t['best_bid']), (100.5, 100.0))
        self.assertTrue(math.isnan(t['volume_24h']))


    def test_futures(self):
        prod = {'products': [{'product_id': 'BIP-20DEC30-CDE', 'display_name': 'BTC Perp', 'price': '62000',
                              'volume_24h': '10', 'approximate_quote_24h_volume': '620000', 'price_increment': '5',
                              'base_min_size': '1', 'fcm_trading_session_details': {'is_session_open': True},
                              'future_product_details': {
                                  'contract_size': '0.01', 'contract_root_unit': 'BTC',
                                  'contract_expiry': '2089-12-30T16:00:00Z', 'funding_rate': '-0.000007',
                                  'funding_interval': '3600s', 'open_interest': '5',
                                  'intraday_margin_rate': {'long_margin_rate': '0.1', 'short_margin_rate': '0.1'},
                                  'overnight_margin_rate': {'long_margin_rate': '0.21', 'short_margin_rate': '0.25'}}}]}
        rows = self.cb({'/products': prod}).futures()
        self.assertEqual(list(rows[0]), records.FUTURE)
        r = rows[0]
        self.assertEqual((r['root'], r['contract_size'], r['perpetual'], r['funding_interval_s'],
                          r['overnight_short_margin']), ('BTC', 0.01, True, 3600.0, 0.25))


class KrakenTest(unittest.TestCase):
    def test_pair(self):
        self.assertEqual(kraken.kraken_pair('BTC-USD'), 'XBTUSD')
        self.assertEqual(kraken.kraken_pair('SOL-USD'), 'SOLUSD')

    def test_candles_and_two_hour(self):
        k = kraken.Kraken(get=fakes.FakeGet({'/OHLC': fakes.kraken_ohlc}), now=lambda: fakes.NOW)
        start = datetime.datetime(2026, 11, 18, 0, tzinfo=UTC)
        rows = k.candles('BTC-USD', 'ONE_HOUR', start, start + datetime.timedelta(hours=4))
        self.assertEqual([r['start'][11:13] for r in rows], ['00', '01', '02', '03'])
        two = k.candles('BTC-USD', 'TWO_HOUR', start, start + datetime.timedelta(hours=4))
        self.assertEqual([(r['start'][11:13], r['volume']) for r in two], [('00', 20.0), ('02', 20.0)])

    def test_error_and_not_provided(self):
        k = kraken.Kraken(get=fakes.FakeGet({'/OHLC': {'error': ['EQuery:Unknown asset pair']}}))
        with self.assertRaises(ProviderError):
            k.candles('ZZZ-USD', 'ONE_HOUR', fakes.NOW, fakes.NOW + datetime.timedelta(hours=1))
        with self.assertRaises(NotProvided):
            k.products()

    def test_ticker(self):
        res = {'error': [], 'result': {'XXBTZUSD': {'c': ['100', '1'], 'b': ['99', '1', '1'], 'a': ['101', '1', '1'],
                                                    'v': ['5', '50']}}}
        t = kraken.Kraken(get=fakes.FakeGet({'/Ticker': res}), now=lambda: fakes.NOW).ticker(['BTC-USD'])
        self.assertEqual((t[0]['product_id'], t[0]['price'], t[0]['volume_24h']), ('BTC-USD', 100.0, 50.0))


class CoinGeckoTest(unittest.TestCase):
    def test_markets_dedupe_key_header(self):
        g = fakes.FakeGet({'/coins/markets': fakes.CG_MARKETS})
        cg = coingecko.CoinGecko(get=g, now=lambda: fakes.NOW, key='demo')
        rows = cg.markets(top=3)
        self.assertEqual([(r['symbol'], r['name']) for r in rows], [('BTC', 'Bitcoin'), ('ETH', 'Ethereum')])
        self.assertEqual(g.calls[0][2], {'x-cg-demo-api-key': 'demo'})
        self.assertNotIn('demo', g.calls[0][0])

    def test_products_backup(self):
        cg = coingecko.CoinGecko(get=fakes.FakeGet({'/coins/markets': fakes.CG_MARKETS}), now=lambda: fakes.NOW,
                                 key='')
        rows = cg.products()
        self.assertEqual([r['product_id'] for r in rows], ['ETH-USD', 'BTC-USD'])
        self.assertEqual(rows[0]['source'], 'coingecko')


class Broken:
    name = 'broken'

    def __getattr__(self, name):
        def f(*a):
            raise http.HttpError('x', 'network')
        return f


class RegistryTest(unittest.TestCase):
    def test_fallback_records_source(self):
        k = kraken.Kraken(get=fakes.FakeGet({'/OHLC': fakes.kraken_ohlc}), now=lambda: fakes.NOW)
        md = registry.MarketData(providers={'coinbase': Broken(), 'kraken': k})
        start = datetime.datetime(2026, 11, 18, tzinfo=UTC)
        rows = md.candles('BTC-USD', 'ONE_HOUR', start, start + datetime.timedelta(hours=2))
        self.assertEqual(rows[0]['source'], 'kraken')
        self.assertEqual(md.last_sources['candles']['source'], 'kraken')
        self.assertEqual(len(md.last_sources['candles']['failed']), 1)

    def test_strict_order_and_all_failed(self):
        md = registry.MarketData(providers={'coinbase': Broken(), 'kraken': Broken()})
        with self.assertRaises(registry.AllFailed):
            md.book('BTC-USD', order=['coinbase'])

    def test_settings_order_and_unknown(self):
        cg = coingecko.CoinGecko(get=fakes.FakeGet({'/coins/markets': fakes.CG_MARKETS}), key='')
        md = registry.MarketData(settings={'data_api': {'products': ['coingecko']}}, providers={'coingecko': cg})
        self.assertEqual(md.products()[0]['source'], 'coingecko')
        with self.assertRaises(ValueError):
            registry.MarketData(settings={'data_api': {'candles': ['binance']}})


class RecordsTest(unittest.TestCase):
    def test_stablecoin_and_iso(self):
        self.assertTrue(records.is_stablecoin('USDC-USD'))
        self.assertFalse(records.is_stablecoin('BTC-USD'))
        self.assertEqual(records.utc_iso(0), '1970-01-01T00:00:00Z')

    def test_empty_book(self):
        m = records.book_metrics([], [(1.0, 1.0)])
        self.assertTrue(math.isnan(m['mid']))
        self.assertEqual(m['bid_depth_2pct_usd'], 0.0)


if __name__ == '__main__':
    unittest.main()
