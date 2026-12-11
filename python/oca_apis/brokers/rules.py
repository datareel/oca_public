# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Coinbase's own order rules for a product, checked the same way by the Coinbase broker (before a request goes
out) and the virtual broker (so DEV sees the rejects production would). The codes are the Coinbase
failure reasons they stand for.

  status         trading_disabled -> PRODUCT_TRADING_DISABLED; cancel_only -> CANCEL_ONLY (no new orders);
                 limit_only -> a MARKET order is LIMIT_ONLY; post_only -> a non post-only order is POST_ONLY_MODE
  size           under base_min_size -> BELOW_MIN_SIZE; not a multiple of
                 base_increment -> INVALID_SIZE_PRECISION
  price          not a multiple of quote_increment -> INVALID_PRICE_PRECISION
  price band     a limit more than `max_through_pct` through the last price -> INVALID_LIMIT_PRICE (limit price
                 protection)
  post only      a post-only limit that would cross the book -> INVALID_LIMIT_PRICE_POST_ONLY
"""

import math

from .base import REJECT, BrokerError

DEFAULT_MAX_THROUGH_PCT = 5.0


def _multiple(value, step, eps=1e-9):
    if not step or step != step or step <= 0:
        return True
    q = value / step
    return abs(q - round(q)) <= eps * max(1.0, abs(q))


def check_product_rules(order, product, last=None, best_bid=None, best_ask=None,
                        max_through_pct=DEFAULT_MAX_THROUGH_PCT):
    """Raise BrokerError('reject', code) when Coinbase would refuse the order for this product; else return it."""
    def bad(why, code):
        raise BrokerError('order %s %s: %s' % (order.get('client_order_id'), order.get('product_id'), why),
                          REJECT, code, order=order)

    if product.get('trading_disabled') or (product.get('status') not in (None, '', 'online')):
        bad('product not tradable now', 'PRODUCT_TRADING_DISABLED')
    if product.get('cancel_only'):
        bad('product is cancel-only', 'CANCEL_ONLY')
    if product.get('limit_only') and order['kind'] == 'MARKET':
        bad('product is limit-only', 'LIMIT_ONLY')
    if product.get('post_only') and not order.get('post_only'):
        bad('product is post-only', 'POST_ONLY_MODE')
    size = order.get('size')
    if size is not None:
        mn = product.get('base_min_size')
        if mn == mn and mn and size < mn:
            bad('size %g under the minimum %g' % (size, mn), 'BELOW_MIN_SIZE')
        if not _multiple(size, product.get('base_increment')):
            bad('size %g not a multiple of %g' % (size, product['base_increment']), 'INVALID_SIZE_PRECISION')
    limit = order.get('limit_price')
    if limit:
        if not _multiple(limit, product.get('quote_increment')):
            bad('price %g not a multiple of %g' % (limit, product['quote_increment']), 'INVALID_PRICE_PRECISION')
        if last and last == last:
            through = (limit / last - 1) * 100 if order['side'] == 'BUY' else (1 - limit / last) * 100
            if through > max_through_pct:
                bad('limit %.2f%% through the last price' % through, 'INVALID_LIMIT_PRICE')
        if order.get('post_only'):
            if order['side'] == 'BUY' and best_ask and not math.isnan(best_ask) and limit >= best_ask:
                bad('post-only buy would cross the ask', 'INVALID_LIMIT_PRICE_POST_ONLY')
            if order['side'] == 'SELL' and best_bid and not math.isnan(best_bid) and limit <= best_bid:
                bad('post-only sell would cross the bid', 'INVALID_LIMIT_PRICE_POST_ONLY')
    return order
