# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
NewsData: read every configured news provider. Settings key `news_api` (shared with oca_prod): the provider names in
order (default: all of providers.NAMES). A keyed provider without its key is skipped as 'not configured'; a provider
that fails is reported and the rest carry on. status() rows: {name, kind, ok, items, error, seconds}.
"""

from __future__ import annotations

import time

from . import providers
from .base import NotConfigured


class NewsData:
    def __init__(self, settings=None, built=None, get=None):
        names = list((settings or {}).get('news_api') or providers.NAMES)
        bad = [n for n in names if n not in providers.NAMES and not (built and n in built)]
        if bad:
            raise ValueError('news_api: unknown providers %s' % ', '.join(bad))
        self.providers = [(built or {}).get(n) or providers.build(n, settings, get) for n in names]
        self.last_status = []

    def fetch(self):
        items, status = [], []
        for p in self.providers:
            t = time.time()
            try:
                got = p.items()
                status.append({'name': p.name, 'kind': p.kind, 'ok': True, 'items': len(got), 'error': '',
                               'seconds': round(time.time() - t, 2)})
                items += got
            except NotConfigured as error:
                status.append({'name': p.name, 'kind': p.kind, 'ok': False, 'items': 0, 'error': 'not configured: %s'
                               % error, 'seconds': 0.0})
            except Exception as error:   # noqa: BLE001 - one source down never stops the others
                status.append({'name': p.name, 'kind': p.kind, 'ok': False, 'items': 0, 'error': str(error)[:200],
                               'seconds': round(time.time() - t, 2)})
        self.last_status = status
        return items, status
