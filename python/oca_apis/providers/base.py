# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The market data provider interface. Every provider returns plain records (oca_apis.records layouts), with
`source` set to its name, so a model never knows or cares which vendor answered.

  products(quote='USD')                       PRODUCT rows, most traded first
  candles(product_id, granularity, start, end) CANDLE rows, oldest first, bars that started in [start, end)
  book(product_id, limit)                     one BOOK row
  ticker(product_ids)                         TICKER rows

A provider that does not have a kind of data raises NotProvided; any other failure raises ProviderError
(an HttpError from oca_apis.http is one), and the registry falls through to the next provider.
"""


class ProviderError(RuntimeError):
    pass


class NotProvided(ProviderError):
    pass


class Provider:
    name = 'base'

    def products(self, quote='USD'):
        raise NotProvided('%s: products' % self.name)

    def candles(self, product_id, granularity, start, end):
        raise NotProvided('%s: candles' % self.name)

    def book(self, product_id, limit=250):
        raise NotProvided('%s: book' % self.name)

    def ticker(self, product_ids):
        raise NotProvided('%s: ticker' % self.name)
