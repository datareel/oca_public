# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The provider registry and the fallback order. Settings name the order per kind of data (shared key with
oca_prod: `data_api`):

  "data_api": {"products": ["coinbase", "coingecko"], "candles": ["coinbase", "kraken"],
               "book": ["coinbase", "kraken"], "ticker": ["coinbase", "kraken"]}

DEV read only: when flags/primary_download names another repo (oca_prod), every kind reads `prod_cache` (PROD's
downloaded data, oca_apis/providers/prod_cache.py) and no vendor is called.
`book` falls back to Kraken only for analysis; the traders read the Coinbase book only (the venue they trade on),
with `MarketData(..., strict=True)` or `order=['coinbase']`.
Every row says which provider answered (`source`), and `last_sources` records the failures that came before it.
"""

import logging

from .base import NotProvided, ProviderError
from .coinbase import Coinbase
from .coingecko import CoinGecko
from .kraken import Kraken
from .prod_cache import ProdCache

log = logging.getLogger(__name__)

PROVIDERS = {'coinbase': Coinbase, 'kraken': Kraken, 'coingecko': CoinGecko, 'prod_cache': ProdCache}
DEFAULT_ORDER = {
    'products': ['coinbase', 'coingecko'],
    'candles': ['coinbase', 'kraken'],
    'book': ['coinbase', 'kraken'],
    'ticker': ['coinbase', 'kraken'],
}


class AllFailed(ProviderError):
    pass


class MarketData:
    def __init__(self, settings=None, providers=None):
        self.order = dict(DEFAULT_ORDER)
        self.order.update(((settings or {}).get('data_api')) or {})
        for kind, names in self.order.items():
            for n in names:
                if n not in PROVIDERS and not (providers and n in providers):
                    raise ValueError('data_api.%s: unknown provider %s' % (kind, n))
        self._providers = dict(providers or {})
        self.last_sources = {}
        # DEV reads what PROD downloaded when flags/primary_download names another repo (owner 11/18)
        from oca_common import flags
        self.read_only = providers is None and not flags.may_download()
        if self.read_only:
            self.order = {k: ['prod_cache'] for k in self.order}

    def provider(self, name):
        if name not in self._providers:
            self._providers[name] = PROVIDERS[name]()
        return self._providers[name]

    def _call(self, kind, method, args, order=None):
        errors = []
        if self.read_only:
            order = ['prod_cache']            # never a vendor in read-only DEV, whatever the caller asked
        for name in order or self.order[kind]:
            try:
                out = getattr(self.provider(name), method)(*args)
            except NotProvided:
                continue
            except Exception as e:  # any vendor failure falls through to the next provider
                errors.append('%s: %s' % (name, e))
                log.warning('%s from %s failed: %s', kind, name, e)
                continue
            if out:
                self.last_sources[kind] = {'source': name, 'failed': errors}
                return out
            errors.append('%s: no data' % name)
        raise AllFailed('%s: every provider failed (%s)' % (kind, '; '.join(errors) or 'none configured'))

    def products(self, quote='USD', order=None):
        return self._call('products', 'products', (quote,), order)

    def candles(self, product_id, granularity, start, end, order=None):
        return self._call('candles', 'candles', (product_id, granularity, start, end), order)

    def book(self, product_id, limit=250, order=None):
        return self._call('book', 'book', (product_id, limit), order)

    def ticker(self, product_ids, order=None):
        return self._call('ticker', 'ticker', (list(product_ids),), order)


def futures_facts():
    """Coinbase futures facts: from Coinbase, or from PROD's snapshot when DEV is read only."""
    from oca_common import flags
    if flags.may_download():
        return Coinbase().futures()
    return ProdCache().futures()
