# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import unittest

from oca_apis.brokers import base, coinbase, registry, rules

PRODUCT = {'product_id': 'BTC-USD', 'status': 'online', 'base_increment': 0.00000001, 'quote_increment': 0.01,
           'base_min_size': 0.0001}


def order(**kw):
    o = {'client_order_id': 'oca-20261118-btc-1', 'product_id': 'BTC-USD', 'side': 'BUY', 'kind': 'LIMIT',
         'size': 0.01, 'limit_price': 90000.0, 'time_in_force': 'GTC', 'market': 'spot'}
    o.update(kw)
    return o


class GateTest(unittest.TestCase):
    def test_dev_is_virtual_only(self):
        self.assertEqual(registry.gate('virtual'), 'virtual')
        for mode in ('paper', 'live'):
            with self.assertRaises(base.ModeRefused):
                registry.gate(mode, 'coinbase')
            with self.assertRaises(base.ModeRefused):
                registry.make('coinbase', mode)
        with self.assertRaises(base.ModeRefused):
            registry.gate('virtual', 'kraken')
        with self.assertRaises(base.ModeRefused):
            registry.gate('dry_run')

    def test_recorded_only(self):
        b = registry.make('coinbase', 'live', recorded={})
        self.assertEqual(b.mode, 'live')
        with self.assertRaises(base.BrokerError):
            coinbase.CoinbaseBroker('live')


class OrderTest(unittest.TestCase):
    def test_ok(self):
        self.assertEqual(base.check_order(order())['side'], 'BUY')

    def test_bad_orders(self):
        for kw, code in [({'side': 'SHORT'}, 'INVALID_SIDE'), ({'kind': 'STOP'}, 'INVALID_ORDER_TYPE'),
                         ({'size': None}, 'INVALID_SIZE'), ({'size': 0}, 'INVALID_SIZE'),
                         ({'quote_size': 100}, 'INVALID_SIZE'), ({'limit_price': None}, 'INVALID_LIMIT_PRICE'),
                         ({'kind': 'STOP_LIMIT'}, 'INVALID_STOP_PRICE'),
                         ({'kind': 'MARKET', 'limit_price': None, 'post_only': True}, 'INVALID_POST_ONLY'),
                         ({'time_in_force': 'DAY'}, 'INVALID_TIME_IN_FORCE'), ({'client_order_id': ''},
                                                                                'INVALID_CLIENT_ORDER_ID')]:
            with self.subTest(code=code):
                with self.assertRaises(base.BrokerError) as cm:
                    base.check_order(order(**kw))
                self.assertEqual((cm.exception.error_class, cm.exception.code), ('reject', code))

    def test_market_quote_size(self):
        base.check_order(order(kind='MARKET', size=None, quote_size=100.0, limit_price=None))


class RulesTest(unittest.TestCase):
    def code(self, o, product=PRODUCT, **kw):
        try:
            rules.check_product_rules(o, product, **kw)
        except base.BrokerError as e:
            return e.code
        return None

    def test_rules(self):
        self.assertIsNone(self.code(order(), last=90000.0))
        self.assertEqual(self.code(order(size=0.00001)), 'BELOW_MIN_SIZE')
        self.assertEqual(self.code(order(size=0.010000005)), 'INVALID_SIZE_PRECISION')
        self.assertEqual(self.code(order(limit_price=90000.005)), 'INVALID_PRICE_PRECISION')
        self.assertEqual(self.code(order(limit_price=95000.0), last=90000.0), 'INVALID_LIMIT_PRICE')
        self.assertIsNone(self.code(order(side='SELL', limit_price=95000.0), last=90000.0))
        self.assertEqual(self.code(order(post_only=True, limit_price=90010.0), best_bid=90000.0, best_ask=90005.0),
                         'INVALID_LIMIT_PRICE_POST_ONLY')
        self.assertEqual(self.code(order(), dict(PRODUCT, cancel_only=True)), 'CANCEL_ONLY')
        self.assertEqual(self.code(order(), dict(PRODUCT, trading_disabled=True)), 'PRODUCT_TRADING_DISABLED')
        self.assertEqual(self.code(order(), dict(PRODUCT, status='delisted')), 'PRODUCT_TRADING_DISABLED')
        self.assertEqual(self.code(order(kind='MARKET', limit_price=None), dict(PRODUCT, limit_only=True)),
                         'LIMIT_ONLY')
        self.assertEqual(self.code(order(), dict(PRODUCT, post_only=True)), 'POST_ONLY_MODE')


class CoinbaseBrokerTest(unittest.TestCase):
    def test_request_bodies(self):
        b = coinbase.request_body(order(post_only=True))
        self.assertEqual(b['order_configuration'],
                         {'limit_limit_gtc': {'base_size': '0.01', 'limit_price': '90000', 'post_only': True}})
        m = coinbase.request_body(order(kind='MARKET', size=None, quote_size=250.5, limit_price=None))
        self.assertEqual(m['order_configuration'], {'market_market_ioc': {'quote_size': '250.5'}})
        s = coinbase.request_body(order(side='SELL', kind='STOP_LIMIT', stop_price=88000.0, limit_price=87900.0))
        self.assertEqual(s['order_configuration']['stop_limit_stop_limit_gtc']['stop_direction'],
                         'STOP_DIRECTION_STOP_DOWN')

    def test_place_success_and_errors(self):
        cid = 'oca-20261118-btc-1'
        rec = {'create_order': {cid: {'success': True, 'success_response': {'order_id': 'abc'}}}}
        b = coinbase.CoinbaseBroker('live', recorded=rec, products={'BTC-USD': PRODUCT})
        out = b.place(order())
        self.assertEqual((out['status'], out['broker_order_id']), ('OPEN', 'abc'))
        self.assertEqual(len(b.sent), 1)
        for reply, cls, unknown in [({'http_status': 429}, 'rate', False), ({'http_status': 401}, 'auth', False),
                                    ({'timeout': True}, 'infra', True), ({'http_status': 502}, 'infra', False),
                                    ({'error_response': {'error': 'INSUFFICIENT_FUND'}}, 'reject', False),
                                    ({'error_response': {'preview_failure_reason': 'PREVIEW_INVALID_LIMIT_PRICE'}},
                                     'reject', False)]:
            with self.subTest(reply=reply):
                b = coinbase.CoinbaseBroker('live', recorded={'create_order': {cid: reply}})
                with self.assertRaises(base.BrokerError) as cm:
                    b.place(order())
                self.assertEqual((cm.exception.error_class, cm.exception.unknown), (cls, unknown))
        b = coinbase.CoinbaseBroker('live', recorded={}, products={'BTC-USD': dict(PRODUCT, cancel_only=True)})
        with self.assertRaises(base.BrokerError) as cm:
            b.place(order())
        self.assertEqual(cm.exception.code, 'CANCEL_ONLY')
        self.assertEqual(b.sent, [])

    def test_read_side(self):
        rec = {'accounts': [{'currency': 'USD', 'available_balance': {'value': '900'}, 'hold': {'value': '100'}},
                            {'currency': 'BTC', 'available_balance': {'value': '0.5'}, 'hold': {'value': '0'}},
                            {'currency': 'ETH', 'available_balance': {'value': '0'}, 'hold': {'value': '0'}}],
               'fills': [{'order_id': 'abc', 'product_id': 'BTC-USD', 'side': 'BUY', 'size': '0.01',
                          'price': '90000', 'commission': '3.6', 'liquidity_indicator': 'MAKER',
                          'trade_time': '2026-11-18T17:00:00Z'}]}
        b = coinbase.CoinbaseBroker('paper', recorded=rec)
        self.assertEqual(b.account(), {'cash': 1000.0, 'available': 900.0, 'hold': 100.0, 'currency': 'USD'})
        self.assertEqual(b.positions(), {'BTC-USD': {'size': 0.5, 'cost': None}})
        f = b.fills()[0]
        self.assertEqual(list(f), base.FILL)
        self.assertEqual((f['fee'], f['liquidity']), (3.6, 'MAKER'))


if __name__ == '__main__':
    unittest.main()
