# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The news providers. Free sources need no key; keyed ones raise NotConfigured without theirs.

  RSS (crypto news): coindesk, cointelegraph, decrypt, theblock, cryptoslate, blockworks, dlnews, beincrypto,
                     bitcoinmagazine
  status:            coinbase_status, kraken_status (Statuspage incidents: outages, delayed withdrawals, by asset)
  regulatory:        sec_crypto (SEC press releases that name crypto, digital assets, tokens or a coin)
  keyed APIs:        cryptopanic (CRYPTOPANIC_API_KEY, EPDB group crypto-news; coin-tagged posts),
                     cryptocompare (CRYPTOCOMPARE_API_KEY, EPDB group crypto-news; coin-tagged news)
"""

from __future__ import annotations

import datetime
import json
import re
import urllib.parse
import urllib.request

from .. import http, keys
from . import feeds
from .base import NewsProvider, NotConfigured, item

RSS = {
    'coindesk': 'https://www.coindesk.com/arc/outboundfeeds/rss/',
    'cointelegraph': 'https://cointelegraph.com/rss',
    'decrypt': 'https://decrypt.co/feed',
    'theblock': 'https://www.theblock.co/rss.xml',
    'cryptoslate': 'https://cryptoslate.com/feed/',
    'blockworks': 'https://blockworks.co/feed',
    'dlnews': 'https://www.dlnews.com/arc/outboundfeeds/rss/',
    'beincrypto': 'https://beincrypto.com/feed/',
    'bitcoinmagazine': 'https://bitcoinmagazine.com/.rss/full/',
}
STATUS = {
    'coinbase_status': 'https://status.coinbase.com/api/v2/incidents.json',
    'kraken_status': 'https://status.kraken.com/api/v2/incidents.json',
}
SEC_URL = 'https://www.sec.gov/news/pressreleases.rss'
SEC_CRYPTO = re.compile(r'\b(crypto\w*|digital asset\w*|token\w*|bitcoin|ether(eum)?|blockchain|stablecoin\w*|'
                        r'defi|nft\w*)\b', re.IGNORECASE)
RATE = {'default': 0.5}           # requests a second per host


def fetch(url, headers=None, timeout=20, opener=None):
    host = urllib.parse.urlsplit(url).netloc
    b = http.budget(host, RATE['default'], burst=2)
    if b is not None:
        b.take()
    req = urllib.request.Request(url, headers={'User-Agent': http.USER_AGENT,
                                               'Accept': 'application/rss+xml, application/xml, application/json',
                                               **(headers or {})})
    with (opener or http.default_opener())(req, timeout=timeout) as resp:
        return resp.read()


class Rss(NewsProvider):
    def __init__(self, name, url, kind='news', get=None):
        self.name, self.url, self.kind, self._get = name, url, kind, get or fetch
        self.host = urllib.parse.urlsplit(url).netloc

    def items(self):
        return feeds.parse_rss(self._get(self.url), self.name, self.kind)


class Status(NewsProvider):
    kind = 'status'

    def __init__(self, name, url, get=None):
        self.name, self.url, self._get = name, url, get or fetch
        self.host = urllib.parse.urlsplit(url).netloc

    def items(self):
        return feeds.parse_statuspage(self._get(self.url), self.name)


class SecCrypto(NewsProvider):
    name, kind = 'sec_crypto', 'regulatory'
    host = 'www.sec.gov'

    def __init__(self, get=None):
        self._get = get or fetch

    def items(self):
        rows = feeds.parse_rss(self._get(SEC_URL), self.name, self.kind)
        return [r for r in rows if SEC_CRYPTO.search(r['title'])]


class CryptoPanic(NewsProvider):
    """CryptoPanic developer API v2 posts (a free key): coin-tagged headlines."""
    name, needs_key, host = 'cryptopanic', True, 'cryptopanic.com'
    URL = 'https://cryptopanic.com/api/developer/v2/posts/'

    def __init__(self, get=None, key=None, settings=None):
        self._get = get or fetch
        self.key = key if key is not None else keys.load_token('cryptopanic')

    def items(self):
        if not self.key:
            raise NotConfigured('cryptopanic: no key (CRYPTOPANIC_API_KEY, EPDB group crypto-news)')
        body = self._get(self.URL + '?' + urllib.parse.urlencode({'auth_token': self.key, 'public': 'true'}))
        out = []
        for p in json.loads(body).get('results') or []:
            url = p.get('original_url') or p.get('url') or ''
            coins = [c.get('code', '').upper() for c in (p.get('instruments') or p.get('currencies') or [])]
            out.append(item(id='cp-%s' % p.get('id'), source=self.name, kind='news',
                            time=feeds.iso(feeds.parse_date(p.get('published_at'))), title=(p.get('title') or '').strip(),
                            url=url, coins=[c for c in coins if c]))
        return out


class CryptoCompare(NewsProvider):
    """CryptoCompare (CoinDesk Data) news v2 (a free key): categories carry the coins."""
    name, needs_key, host = 'cryptocompare', True, 'min-api.cryptocompare.com'
    URL = 'https://min-api.cryptocompare.com/data/v2/news/?lang=EN'

    def __init__(self, get=None, key=None, settings=None):
        self._get = get or fetch
        self.key = key if key is not None else keys.load_token('cryptocompare')

    def items(self):
        if not self.key:
            raise NotConfigured('cryptocompare: no key (CRYPTOCOMPARE_API_KEY, EPDB group crypto-news)')
        body = self._get(self.URL, headers={'authorization': 'Apikey %s' % self.key})
        out = []
        for d in json.loads(body).get('Data') or []:
            cats = [c.strip().upper() for c in (d.get('categories') or '').split('|') if c.strip()]
            when = datetime.datetime.fromtimestamp(int(d.get('published_on') or 0), datetime.timezone.utc) \
                if d.get('published_on') else None
            out.append(item(id='cc-%s' % d.get('id'), source=self.name, kind='news', time=feeds.iso(when),
                            title=(d.get('title') or '').strip(), url=d.get('url') or '',
                            coins=[c for c in cats if c.isalnum() and len(c) <= 10]))
        return out


def build(name, settings=None, get=None):
    if name in RSS:
        return Rss(name, RSS[name], get=get)
    if name in STATUS:
        return Status(name, STATUS[name], get=get)
    if name == 'sec_crypto':
        return SecCrypto(get=get)
    if name == 'cryptopanic':
        return CryptoPanic(get=get, settings=settings)
    if name == 'cryptocompare':
        return CryptoCompare(get=get, settings=settings)
    raise KeyError('unknown news provider %r' % name)


NAMES = tuple(RSS) + tuple(STATUS) + ('sec_crypto', 'cryptopanic', 'cryptocompare')
