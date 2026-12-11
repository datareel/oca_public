# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The broker interface every OCA trader talks to, and the order / fill records it passes. The same shape as OSA's
broker framework (osa_sip broker/base.py), with crypto sizes (fractional base units) and Coinbase's order kinds.

  account()                    {'cash', 'available', 'hold', 'currency'}
  positions()                  {product_id: {'size', 'cost'}}
  place(order)                 the order dict back with 'status' and 'broker_order_id'; raises BrokerError
  cancel(client_order_id)
  orders(day=None)             every order the broker knows for the OCA day
  fills(since=None)            FILL rows

Order dict (ORDER layout): client_order_id (the trader's id, unique, used for replay seeds and reconcile),
product_id, side BUY / SELL, kind LIMIT / MARKET / STOP_LIMIT, size (base units) or quote_size (USD, MARKET BUY
only), limit_price, stop_price, post_only, time_in_force GTC / GTD / IOC / FOK, market 'spot' (or 'futures' in
phase 10), placed_at (UTC ISO).

BrokerError.error_class (OSA's classes, the kill switch counts only 'infra'):
  'auth'    credentials refused
  'reject'  the broker refused this one order (size, price, funds, product status); the account is fine
  'rate'    too many requests: slow down
  'infra'   connection, timeout, 5xx, an unknown answer
  An order whose state is unknown (a timeout after sending) is BrokerError(..., unknown=True): the trader must
  reconcile it from orders()/fills() before placing again.
"""

ORDER = ['client_order_id', 'product_id', 'side', 'kind', 'size', 'quote_size', 'limit_price', 'stop_price',
         'post_only', 'time_in_force', 'market', 'placed_at', 'status', 'broker_order_id', 'reason']
FILL = ['client_order_id', 'broker_order_id', 'product_id', 'side', 'size', 'price', 'fee', 'liquidity',
        'time', 'source']

SIDES = ('BUY', 'SELL')
KINDS = ('LIMIT', 'MARKET', 'STOP_LIMIT')
TIME_IN_FORCE = ('GTC', 'GTD', 'IOC', 'FOK')
STATUSES = ('OPEN', 'PARTIAL', 'FILLED', 'CANCELLED', 'REJECTED', 'EXPIRED', 'UNKNOWN')

INFRA, AUTH, REJECT, RATE = 'infra', 'auth', 'reject', 'rate'
ERROR_CLASSES = (INFRA, AUTH, REJECT, RATE)


class BrokerError(Exception):
    def __init__(self, message, error_class=INFRA, code='', unknown=False, order=None):
        if error_class not in ERROR_CLASSES:
            raise ValueError('error_class must be one of %s' % (ERROR_CLASSES,))
        super().__init__(message)
        self.error_class, self.code, self.unknown = error_class, code, unknown
        self.order = order or {}


class ModeRefused(BrokerError):
    """The live gate refused a mode (DEV trades virtual only)."""

    def __init__(self, message):
        super().__init__(message, REJECT, 'MODE_REFUSED')


class Broker:
    name = 'base'
    mode = 'virtual'

    def account(self):
        raise NotImplementedError

    def positions(self):
        raise NotImplementedError

    def place(self, order):
        raise NotImplementedError

    def cancel(self, client_order_id):
        raise NotImplementedError

    def orders(self, day=None):
        raise NotImplementedError

    def fills(self, since=None):
        raise NotImplementedError


def check_order(order):
    """The order's own fields (not the product rules): raises BrokerError('reject') on a malformed order."""
    def bad(why, code):
        raise BrokerError('order %s: %s' % (order.get('client_order_id'), why), REJECT, code, order=order)

    if not order.get('client_order_id'):
        bad('no client_order_id', 'INVALID_CLIENT_ORDER_ID')
    if order.get('side') not in SIDES:
        bad('side must be BUY or SELL', 'INVALID_SIDE')
    kind = order.get('kind')
    if kind not in KINDS:
        bad('kind must be one of %s' % (KINDS,), 'INVALID_ORDER_TYPE')
    if order.get('market', 'spot') not in ('spot', 'futures'):
        bad('market must be spot or futures', 'INVALID_MARKET')
    size, quote_size = order.get('size'), order.get('quote_size')
    if quote_size is not None and not (kind == 'MARKET' and order['side'] == 'BUY'):
        bad('quote_size only on a MARKET BUY', 'INVALID_SIZE')
    if (size is None) == (quote_size is None):
        bad('give size or quote_size, not both', 'INVALID_SIZE')
    if (size is not None and size <= 0) or (quote_size is not None and quote_size <= 0):
        bad('size must be over 0', 'INVALID_SIZE')
    if kind in ('LIMIT', 'STOP_LIMIT') and not (order.get('limit_price') or 0) > 0:
        bad('a %s needs limit_price' % kind, 'INVALID_LIMIT_PRICE')
    if kind == 'STOP_LIMIT' and not (order.get('stop_price') or 0) > 0:
        bad('a STOP_LIMIT needs stop_price', 'INVALID_STOP_PRICE')
    if order.get('post_only') and kind != 'LIMIT':
        bad('post_only only on a LIMIT', 'INVALID_POST_ONLY')
    if order.get('time_in_force', 'GTC') not in TIME_IN_FORCE:
        bad('time_in_force must be one of %s' % (TIME_IN_FORCE,), 'INVALID_TIME_IN_FORCE')
    return order
