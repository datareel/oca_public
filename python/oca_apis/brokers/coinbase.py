# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The Coinbase broker (Advanced Trade). In oca_public it runs only on recorded answers (`recorded`, a dict of
canned API replies) for parity tests: it never opens a connection or reads a trading key here; the registry's
live gate refuses it otherwise. In production (oca_prod) the same requests go to the real API.

Read side: account (the USD account), positions (non-USD balances), orders, fills, all mapped to the base.py
records. Write side: place() checks the order (base.check_order) and the product rules (rules.py) exactly as
the real broker would, then builds the Coinbase create-order request body (order_configuration) and
"sends" it to the recorded reply. A recorded failure maps to BrokerError classes the same way a live one would.
"""

from . import rules
from .base import AUTH, INFRA, RATE, REJECT, Broker, BrokerError, check_order

PREVIEW_REJECT_CODES = ('INSUFFICIENT_FUND', 'INVALID_LIMIT_PRICE_POST_ONLY', 'INVALID_LIMIT_PRICE',
                        'INVALID_SIZE_PRECISION', 'INVALID_PRICE_PRECISION', 'BELOW_MIN_SIZE',
                        'PRODUCT_TRADING_DISABLED', 'CANCEL_ONLY', 'LIMIT_ONLY', 'POST_ONLY_MODE',
                        'UNKNOWN_FAILURE_REASON', 'UNSUPPORTED_ORDER_CONFIGURATION', 'INVALID_SIDE')


def request_body(order):
    """The Coinbase create_order body for an ORDER dict (sizes and prices as strings, as the API wants)."""
    kind, tif = order['kind'], order.get('time_in_force', 'GTC')

    def s(x):
        return ('%.12f' % x).rstrip('0').rstrip('.')

    if kind == 'MARKET':
        cfg = {'market_market_ioc': ({'quote_size': s(order['quote_size'])} if order.get('quote_size') is not None
                                     else {'base_size': s(order['size'])})}
    elif kind == 'LIMIT':
        key = {'GTC': 'limit_limit_gtc', 'GTD': 'limit_limit_gtd', 'FOK': 'limit_limit_fok',
               'IOC': 'sor_limit_ioc'}[tif]
        body = {'base_size': s(order['size']), 'limit_price': s(order['limit_price'])}
        if tif in ('GTC', 'GTD'):
            body['post_only'] = bool(order.get('post_only'))
        if tif == 'GTD':
            body['end_time'] = order['end_time']
        cfg = {key: body}
    else:  # STOP_LIMIT
        side_dir = 'STOP_DIRECTION_STOP_DOWN' if order['side'] == 'SELL' else 'STOP_DIRECTION_STOP_UP'
        cfg = {'stop_limit_stop_limit_gtc': {'base_size': s(order['size']), 'limit_price': s(order['limit_price']),
                                             'stop_price': s(order['stop_price']), 'stop_direction': side_dir}}
    return {'client_order_id': order['client_order_id'], 'product_id': order['product_id'],
            'side': order['side'], 'order_configuration': cfg}


def error_from_reply(reply, order):
    """A failed create_order reply (or an HTTP status) as a BrokerError."""
    status = reply.get('http_status')
    if status in (401, 403):
        return BrokerError('coinbase: credentials refused', AUTH, 'UNAUTHORIZED', order=order)
    if status == 429:
        return BrokerError('coinbase: rate limited', RATE, 'RATE_LIMIT', order=order)
    if reply.get('timeout'):
        return BrokerError('coinbase: timeout after sending: order state unknown', INFRA, 'TIMEOUT',
                           unknown=True, order=order)
    if status is not None and status >= 500:
        return BrokerError('coinbase: server error %s' % status, INFRA, 'SERVER', order=order)
    err = reply.get('error_response') or {}
    code = err.get('error') or err.get('preview_failure_reason') or reply.get('failure_reason') or ''
    if code in PREVIEW_REJECT_CODES or code.startswith('PREVIEW_') or status in (400, 422):
        return BrokerError('coinbase: order refused: %s' % (err.get('message') or code), REJECT,
                           code.replace('PREVIEW_', ''), order=order)
    return BrokerError('coinbase: unknown answer', INFRA, code or 'UNKNOWN', order=order)


class CoinbaseBroker(Broker):
    name = 'coinbase'

    def __init__(self, mode, settings=None, recorded=None, products=None):
        if recorded is None:
            raise BrokerError('coinbase broker: oca_public runs it on recorded replies only', REJECT,
                              'MODE_REFUSED')
        self.mode = mode
        self.settings = settings or {}
        self.recorded = recorded
        self.products = products or {}
        self.sent = []

    def _reply(self, name, key=None):
        r = self.recorded.get(name)
        if isinstance(r, dict) and key is not None and key in r:
            return r[key]
        return r

    def account(self):
        for a in self._reply('accounts') or []:
            if a.get('currency') == 'USD':
                avail = float((a.get('available_balance') or {}).get('value', 0))
                hold = float((a.get('hold') or {}).get('value', 0))
                return {'cash': avail + hold, 'available': avail, 'hold': hold, 'currency': 'USD'}
        return {'cash': 0.0, 'available': 0.0, 'hold': 0.0, 'currency': 'USD'}

    def positions(self):
        out = {}
        for a in self._reply('accounts') or []:
            cur = a.get('currency')
            size = float((a.get('available_balance') or {}).get('value', 0)) + \
                float((a.get('hold') or {}).get('value', 0))
            if cur and cur != 'USD' and size > 0:
                out['%s-USD' % cur] = {'size': size, 'cost': None}
        return out

    def place(self, order):
        check_order(order)
        product = self.products.get(order['product_id'])
        if product is not None:
            quote = (self.recorded.get('quotes') or {}).get(order['product_id'], {})
            rules.check_product_rules(order, product, quote.get('price'), quote.get('best_bid'),
                                      quote.get('best_ask'))
        body = request_body(order)
        self.sent.append(body)
        reply = self._reply('create_order', order['client_order_id']) or {}
        if not reply.get('success'):
            raise error_from_reply(reply, order)
        out = dict(order)
        out.update(status='OPEN', broker_order_id=(reply.get('success_response') or {}).get('order_id'))
        return out

    def cancel(self, client_order_id):
        return {'client_order_id': client_order_id, 'status': 'CANCELLED'}

    def orders(self, day=None):
        return list(self._reply('orders') or [])

    def fills(self, since=None):
        out = []
        for f in self._reply('fills') or []:
            out.append({'client_order_id': f.get('client_order_id'), 'broker_order_id': f.get('order_id'),
                        'product_id': f.get('product_id'), 'side': f.get('side'), 'size': float(f.get('size', 0)),
                        'price': float(f.get('price', 0)), 'fee': float(f.get('commission', 0)),
                        'liquidity': f.get('liquidity_indicator'), 'time': f.get('trade_time'),
                        'source': 'coinbase'})
        return out
