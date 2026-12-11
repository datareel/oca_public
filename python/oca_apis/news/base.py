# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The news provider interface. items() returns NEWS_ITEM rows (dict, fixed key order):

  id        a stable id: the source's own id, or sha1 of the url (16 hex)
  source    the provider name
  kind      news | status | regulatory
  time      published, UTC ISO with a Z ('' when the source gives none)
  title     the headline (never article text)
  url       the link
  coins     the coin symbols the SOURCE tagged (CryptoPanic, CryptoCompare), upper case; [] for plain feeds
  extra     small source facts (status impact and components), {} for most

NotConfigured: a keyed provider without its key (the registry skips it and says so).
"""

NEWS_ITEM = ['id', 'source', 'kind', 'time', 'title', 'url', 'coins', 'extra']
KINDS = ('news', 'status', 'regulatory')


class NotConfigured(RuntimeError):
    pass


class NewsProvider:
    name = 'base'
    kind = 'news'
    host = ''
    needs_key = False

    def items(self):
        raise NotImplementedError


def item(**kw):
    out = {k: kw.get(k) for k in NEWS_ITEM}
    out['coins'] = list(out['coins'] or [])
    out['extra'] = dict(out['extra'] or {})
    for k in ('id', 'source', 'kind', 'time', 'title', 'url'):
        out[k] = out[k] or ''
    return out
