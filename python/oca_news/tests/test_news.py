# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""oca_news on made-up feeds (no network, no copied third-party content)."""

import datetime
import json
import tempfile
import unittest

from oca_news import learn, match, rating, sources, store

UTC = datetime.timezone.utc
NOW = datetime.datetime(2026, 11, 18, 20, 0, tzinfo=UTC)
PRODUCTS = [{'product_id': 'BTC-USD', 'symbol': 'BTC', 'name': 'Bitcoin'},
            {'product_id': 'SOL-USD', 'symbol': 'SOL', 'name': 'Solana'},
            {'product_id': 'NEAR-USD', 'symbol': 'NEAR', 'name': 'NEAR Protocol'},
            {'product_id': 'STX-USD', 'symbol': 'STX', 'name': 'Stacks'},
            {'product_id': 'SHIB-USD', 'symbol': 'SHIB', 'name': 'Shiba Inu'},
            {'product_id': 'OP-USD', 'symbol': 'OP', 'name': 'Optimism'}]
RSS = b"""<?xml version="1.0"?><rss version="2.0"><channel>
<item><title>Example exchange hacked, SOL drained</title><link>https://example.com/a</link>
<pubDate>Wed, 18 Nov 2026 18:00:00 GMT</pubDate></item>
<item><title>Bitcoin rallies to a record high</title><link>https://example.com/b</link>
<pubDate>Wed, 18 Nov 2026 19:00:00 GMT</pubDate></item>
<item><title>Prices near the top of the range</title><link>https://example.com/c</link>
<pubDate>Wed, 18 Nov 2026 19:30:00 GMT</pubDate></item>
</channel></rss>"""
ATOM = b"""<?xml version="1.0"?><feed xmlns="http://www.w3.org/2005/Atom"><entry><title>Shiba Inu partners with a
payments firm</title><link href="https://example.com/d"/><published>2026-11-18T17:00:00Z</published></entry></feed>"""
STATUS = json.dumps({'incidents': [
    {'id': 'x1', 'name': 'Delayed withdrawals - Solana', 'status': 'investigating', 'impact': 'minor',
     'updated_at': '2026-11-18T19:45:00Z', 'shortlink': 'https://example.com/s1', 'components': [{'name': 'SOL'}]},
    {'id': 'x2', 'name': 'Degraded performance', 'status': 'resolved', 'updated_at': '2026-11-17T10:00:00Z'}]}).encode()


class NewsTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.env = {'OCA_DATA': self.tmp.name}
        self.idx = match.index(PRODUCTS)

    def tearDown(self):
        self.tmp.cleanup()

    def test_parsers(self):
        rss = sources.parse_rss(RSS, 'ex')
        self.assertEqual([i['time'] for i in rss], ['2026-11-18T18:00:00Z', '2026-11-18T19:00:00Z',
                                                    '2026-11-18T19:30:00Z'])
        atom = sources.parse_rss(ATOM, 'ex')
        self.assertEqual(atom[0]['url'], 'https://example.com/d')
        st = sources.parse_statuspage(STATUS, 'status')
        self.assertEqual(st[0]['title'], 'Delayed withdrawals - Solana: investigating')
        self.assertEqual(st[0]['kind'], 'status')
        self.assertEqual(st[0]['extra']['components'], ['SOL'])

    def test_match(self):
        self.assertEqual(match.coins('Example exchange hacked, SOL drained', self.idx), ['SOL-USD'])
        self.assertEqual(match.coins('Prices near the top of the range', self.idx), [])
        self.assertEqual(match.coins('Miners sell their Stacks', self.idx), [])
        self.assertEqual(match.coins('STX and $OP jump while Bitcoin waits', self.idx),
                         ['STX-USD', 'OP-USD', 'BTC-USD'])
        self.assertEqual(match.coins('OP is a word here', self.idx), [])
        self.assertEqual(match.coins('Shiba Inu partners', self.idx), ['SHIB-USD'])

    def test_rating(self):
        self.assertEqual(rating.rate('Exchange hacked, coins drained')['tone'], 'bearish')
        self.assertEqual(rating.rate('Bitcoin rallies to a record high')['tone'], 'bullish')
        r = rating.rate('Partnership announced days before the exploit')
        self.assertEqual((r['tone'], r['weight']), ('bearish', 3))         # bearish wins a tie of signals
        self.assertEqual(rating.rate('Coinbase lists XYZ')['tags'], ['listing'])
        self.assertEqual(rating.rate('Delayed withdrawals: investigating', 'status')['tone'], 'bearish')
        self.assertEqual(rating.rate('Delayed withdrawals: resolved', 'status')['tone'], 'neutral')
        self.assertEqual(rating.rate('Weekly market notes')['weight'], 0)
        # crash wording the 12/23 simulator night found rated neutral
        r = rating.rate('Bitcoin slides 6% as a large exchange halts withdrawals')
        self.assertEqual((r['tone'], r['weight'], r['tags']), ('bearish', 3, ['outage', 'selloff']))
        for t in ('Exchange pauses deposits', 'Lender suspends customer withdrawals', 'Platform froze withdrawals'):
            self.assertEqual((rating.rate(t)['tone'], rating.rate(t)['weight']), ('bearish', 3), t)
        for t in ('Ether drops 8%', 'SOL dropped below 100', 'Bitcoin sinks', 'Altcoins sank overnight', 'XRP dives',
                  'Prices slid', 'Bitcoin slide deepens'):
            self.assertEqual(rating.rate(t)['tags'], ['selloff'], t)
        for t in ('Wallet drops support for an old chain', 'Regulator drops case against exchange'):
            self.assertEqual(rating.rate(t)['weight'], 0, t)

    def test_index_products_fallback(self):
        from oca_news import cli

        def down():
            raise RuntimeError('every provider failed (coinbase: api.coinbase.com: server (HTTP 503))')
        rows, note = cli.index_products(down, self.env)                          # no snapshot either: unmatched
        self.assertEqual(rows, [])
        self.assertIn('stored unmatched', note)
        import os
        d = os.path.join(self.tmp.name, 'var', 'oca_market', 'products')
        os.makedirs(d)
        with open(os.path.join(d, '2026-11-17.jsonl'), 'w') as f:
            f.write(json.dumps(PRODUCTS[0]) + '\n')
        with open(os.path.join(d, '2026-11-18.jsonl'), 'w') as f:
            for r in PRODUCTS + [dict(PRODUCTS[1], name='Solana (later row)')]:
                f.write(json.dumps(r) + '\n')
            f.write('not json\n')
        rows, note = cli.index_products(down, self.env)                          # the newest day, last row each
        self.assertEqual([r['product_id'] for r in rows], [p['product_id'] for p in PRODUCTS])
        self.assertEqual(rows[1]['name'], 'Solana (later row)')
        self.assertIn('snapshot of 2026-11-18 (6 products)', note)
        self.assertEqual(cli.index_products(lambda: PRODUCTS[:2], self.env), (PRODUCTS[:2], ''))

    def test_learn_without_products_is_not_an_error(self):
        import os
        from unittest import mock
        from oca_news import cli

        def down():
            raise RuntimeError('every provider failed (coinbase: 503)')
        with mock.patch.dict(os.environ, self.env):
            self.assertEqual(cli.main(['learn'], live=down), 0)          # no snapshot: skipped, rc 0

    def test_breaking_exchange_halt_without_coin(self):
        rss = (b'<?xml version="1.0"?><rss version="2.0"><channel><item><title>A large exchange halts withdrawals'
               b'</title><link>https://example.com/h</link><pubDate>Wed, 18 Nov 2026 19:50:00 GMT</pubDate></item>'
               b'<item><title>Unnamed protocol exploited</title><link>https://example.com/x</link>'
               b'<pubDate>Wed, 18 Nov 2026 19:51:00 GMT</pubDate></item></channel></rss>')
        store.add(sources.parse_rss(rss, 'ex'), match.index([]), NOW, self.env)  # products down: unmatched
        items, fresh = store.breaking(NOW, 60, (), self.env)
        self.assertEqual([(i['title'], i['market_wide']) for i in items],
                         [('A large exchange halts withdrawals', True), ('Unnamed protocol exploited', False)])
        self.assertEqual([f['title'] for f in fresh], ['A large exchange halts withdrawals'])

    def test_store_hot_and_learn(self):
        items = sources.parse_rss(RSS, 'ex') + sources.parse_rss(ATOM, 'ex') + sources.parse_statuspage(STATUS, 'st')
        new = store.add(items, self.idx, NOW, self.env)
        self.assertEqual(len(new), len(items))
        self.assertEqual(store.add(items, self.idx, NOW, self.env), [])          # each headline once
        day = datetime.date(2026, 11, 18)
        self.assertEqual(len(store.read_day(day, self.env)), 5)                 # the 11/17 incident is another day
        hot = store.hot(NOW, 24, self.env)
        self.assertEqual(hot['SOL-USD']['items'], 2)           # the status incident names SOL by its component
        self.assertEqual(hot['SOL-USD']['bearish'], 2)
        self.assertEqual(hot['BTC-USD']['bullish'], 1)
        cases = learn.cases([{'product_id': 'SOL-USD', 'change_24h_pct': -22.0},
                             {'product_id': 'BTC-USD', 'change_24h_pct': 3.0},
                             {'product_id': 'NEAR-USD', 'change_24h_pct': 40.0}], NOW, self.env)
        self.assertEqual([(c['product_id'], c['direction'], c['items_before']) for c in cases],
                         [('SOL-USD', 'dump', 2), ('NEAR-USD', 'runner', 0)])
        path, saved = learn.save(cases, NOW, self.env)
        self.assertEqual(len(saved), 2)
        self.assertEqual(learn.save(cases, NOW, self.env)[1], [])
        s = learn.summary(self.env)
        self.assertEqual((s['cases'], s['with_news']), (2, 1))
        self.assertEqual(s['by_tag']['no_news'], {'runner': 1, 'dump': 0})
        items, fresh = store.breaking(NOW, 24 * 60, (), self.env)               # strong headlines of the window
        self.assertTrue(all(i['weight'] >= 2 for i in items))
        self.assertTrue(all(f['tone'] == 'bearish' for f in fresh))
        self.assertEqual(store.breaking(NOW, 24 * 60, [f['id'] for f in fresh], self.env)[1], [])   # alerted once

    def test_db_feed(self):
        from oca_db import jsonl
        from oca_db.feeds import news
        items = sources.parse_rss(RSS, 'ex')
        rows = store.add(items, self.idx, NOW, self.env)
        objs = news.news_objects(datetime.date(2026, 11, 18), rows, store.hot(NOW, 24, self.env), NOW)
        path, n = jsonl.append('news', datetime.date(2026, 11, 18), objs, self.env)
        counts = jsonl.check(path)
        self.assertEqual((counts['NewsDay'], counts['NewsItem']), (1, 3))
        self.assertEqual(counts['HotEntry'], 2)


if __name__ == '__main__':
    unittest.main()
