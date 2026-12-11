# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The crypto Fear & Greed index from alternative.me (free, no key): 0 = extreme fear, 100 = extreme greed, once a
day. Used by TAM and as part of the CIP market state. Ported from open_crypto oca_market/sentiment.py.
"""

import datetime

from oca_apis import http

URL = 'https://api.alternative.me/fng/'
COLUMNS = ['date', 'value', 'label']


def fear_greed_rows(days=30, get=http.get_json):
    """Daily values, newest first: {'date' (UTC YYYY-MM-DD), 'value', 'label'}."""
    data = get(URL, {'limit': days, 'format': 'json'}) or {}
    rows = []
    for d in data.get('data') or []:
        day = datetime.datetime.fromtimestamp(int(d['timestamp']), datetime.timezone.utc).strftime('%Y-%m-%d')
        rows.append({'date': day, 'value': int(d['value']), 'label': d.get('value_classification', '')})
    return rows


def fear_greed(days=30, get=http.get_json):
    """The same rows as a pandas table (open_crypto's interface)."""
    import pandas as pd
    return pd.DataFrame(fear_greed_rows(days, get), columns=COLUMNS)


def label(value):
    """The alternative.me bands, for a value computed or stored elsewhere."""
    if value is None or value != value:
        return ''
    if value < 25:
        return 'Extreme Fear'
    if value < 47:
        return 'Fear'
    if value <= 54:
        return 'Neutral'
    if value <= 75:
        return 'Greed'
    return 'Extreme Greed'
