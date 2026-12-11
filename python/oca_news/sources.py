# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The news sources, now the news API stack (oca_apis.news): providers named by settings `news_api`, read by
oca_apis.news.registry.NewsData. This module keeps the old names for the store and the tests.
"""

from __future__ import annotations

from oca_apis.news import feeds, providers
from oca_apis.news.registry import NewsData

parse_rss = feeds.parse_rss
parse_statuspage = feeds.parse_statuspage
NAMES = providers.NAMES


def fetch_all(settings=None, get=None):
    """(items, status) from every configured provider."""
    return NewsData(settings, get=get).fetch()
