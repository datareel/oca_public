# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import json
import unittest

import xml.etree.ElementTree as ET

from oca_apis.news import feeds, providers, registry
from oca_apis.news.base import NEWS_ITEM

RSS = b"""<?xml version="1.0"?><rss version="2.0"><channel>
<item><title>SEC charges a token issuer</title><link>https://example.com/1</link><pubDate>Wed, 18 Nov 2026 18:00:00 GMT</pubDate></item>
<item><title>SEC charges a bond fund manager</title><link>https://example.com/2</link><pubDate>Wed, 18 Nov 2026 18:30:00 GMT</pubDate></item>
</channel></rss>"""
PANIC = json.dumps({'results': [{'id': 7, 'title': 'Made-up headline', 'published_at': '2026-11-18T18:00:00Z',
                                 'original_url': 'https://example.com/p', 'instruments': [{'code': 'sol'}]}]}).encode()
CC = json.dumps({'Data': [{'id': 9, 'title': 'Another made-up headline', 'url': 'https://example.com/c',
                           'published_on': 1795027200, 'categories': 'BTC|Regulation|ETH'}]}).encode()


def getter(routes):
    calls = []

    def get(url, headers=None):
        calls.append((url, headers))
        for k, v in routes.items():
            if k in url:
                return v
        raise RuntimeError('no route')
    get.calls = calls
    return get


class NewsApiTest(unittest.TestCase):
    def test_sec_filter_and_layout(self):
        rows = providers.SecCrypto(get=getter({'sec.gov': RSS})).items()
        self.assertEqual([r['title'] for r in rows], ['SEC charges a token issuer'])
        self.assertEqual(list(rows[0]), NEWS_ITEM)
        self.assertEqual(rows[0]['kind'], 'regulatory')

    def test_keyed_providers(self):
        with self.assertRaises(providers.NotConfigured):
            providers.CryptoPanic(key='').items()
        g = getter({'cryptopanic': PANIC})
        rows = providers.CryptoPanic(get=g, key='k1').items()
        self.assertEqual((rows[0]['id'], rows[0]['coins'], rows[0]['url']), ('cp-7', ['SOL'], 'https://example.com/p'))
        g2 = getter({'cryptocompare': CC})
        rows = providers.CryptoCompare(get=g2, key='k2').items()
        self.assertEqual(rows[0]['coins'], ['BTC', 'REGULATION', 'ETH'])   # the store keeps only real coin symbols
        self.assertEqual(g2.calls[0][1], {'authorization': 'Apikey k2'})
        self.assertNotIn('k2', g2.calls[0][0])

    def test_registry_status(self):
        good = providers.Rss('ex', 'https://example.com/rss', get=getter({'example.com': RSS}))
        bad = providers.Rss('down', 'https://down.example/rss', get=getter({}))
        nd = registry.NewsData({'news_api': ['ex', 'down', 'cryptopanic']},
                               built={'ex': good, 'down': bad, 'cryptopanic': providers.CryptoPanic(key='')})
        items, status = nd.fetch()
        self.assertEqual(len(items), 2)
        by = {s['name']: s for s in status}
        self.assertTrue(by['ex']['ok'])
        self.assertFalse(by['down']['ok'])
        self.assertTrue(by['cryptopanic']['error'].startswith('not configured'))
        with self.assertRaises(ValueError):
            registry.NewsData({'news_api': ['nope']})


class FeedLimitsTest(unittest.TestCase):
    """A feed is untrusted input: over 16 MB or nested over 256 elements is a parse error (oca_prod news.h)."""

    def test_normal_feed(self):
        body = b'<rss><channel><item><title>t</title><link>https://example.com/a</link></item></channel></rss>'
        self.assertEqual(len(feeds.parse_rss(body, 's')), 1)

    def test_deep_feed_refused(self):
        with self.assertRaises(ET.ParseError):
            feeds.parse_rss(b'<a>' * 300 + b'</a>' * 300, 's')

    def test_big_feed_refused(self):
        with self.assertRaises(ET.ParseError):
            feeds.parse_rss(b'<rss>' + b' ' * (feeds.MAX_FEED_BYTES + 1) + b'</rss>', 's')


if __name__ == '__main__':
    unittest.main()
