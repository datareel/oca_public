# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""RSS 2.0 / Atom and Statuspage (incidents.json) parsers -> NEWS_ITEM rows. Standard library XML only."""

from __future__ import annotations

import datetime
import email.utils
import hashlib
import json
import xml.etree.ElementTree as ET

from .base import item


def iso(dt):
    if dt is None:
        return ''
    if dt.tzinfo is None:
        dt = dt.replace(tzinfo=datetime.timezone.utc)
    return dt.astimezone(datetime.timezone.utc).strftime('%Y-%m-%dT%H:%M:%SZ')


def parse_date(text):
    if not text:
        return None
    try:
        return email.utils.parsedate_to_datetime(text)
    except (TypeError, ValueError):
        pass
    try:
        return datetime.datetime.fromisoformat(text.strip().replace('Z', '+00:00'))
    except ValueError:
        return None


def url_id(url):
    return hashlib.sha1(url.encode('utf-8')).hexdigest()[:16]


MAX_FEED_BYTES = 16 << 20     # a feed is untrusted input (release review 12/09/2026, as oca_prod news.h parse_xml)
MAX_FEED_DEPTH = 256


def parse_feed_xml(body: bytes):
    """The feed's root element; ET.ParseError for a feed over 16 MB or nested over 256 elements (oca_prod's limits)."""
    if len(body) > MAX_FEED_BYTES:
        raise ET.ParseError('feed over 16 MB')
    parser = ET.XMLPullParser(events=('start', 'end'))
    parser.feed(body)
    parser.close()
    depth, root = 0, None
    for event, el in parser.read_events():
        if event == 'start':
            depth += 1
            root = el if root is None else root
            if depth > MAX_FEED_DEPTH:
                raise ET.ParseError('nested over 256 elements')
        else:
            depth -= 1
    if root is None:
        raise ET.ParseError('no element found')
    return root


def parse_rss(body: bytes, source: str, kind: str = 'news') -> list:
    root = parse_feed_xml(body)
    out = []
    atom = '{http://www.w3.org/2005/Atom}'
    for it in root.iter('item'):
        title = (it.findtext('title') or '').strip()
        link = (it.findtext('link') or '').strip()
        when = parse_date(it.findtext('pubDate') or it.findtext('{http://purl.org/dc/elements/1.1/}date'))
        if title and link:
            out.append(item(id=url_id(link), source=source, kind=kind, time=iso(when), title=title, url=link))
    for it in root.iter(atom + 'entry'):
        title = (it.findtext(atom + 'title') or '').strip()
        el = it.find(atom + 'link')
        link = el.get('href', '') if el is not None else ''
        when = parse_date(it.findtext(atom + 'published') or it.findtext(atom + 'updated'))
        if title and link:
            out.append(item(id=url_id(link), source=source, kind=kind, time=iso(when), title=title, url=link))
    return out


def parse_statuspage(body: bytes, source: str, kind: str = 'status') -> list:
    doc = json.loads(body)
    out = []
    for inc in doc.get('incidents') or []:
        when = parse_date(inc.get('updated_at') or inc.get('created_at'))
        out.append(item(id='inc-%s-%s' % (inc.get('id'), inc.get('status')), source=source, kind=kind, time=iso(when),
                        title='%s: %s' % ((inc.get('name') or '').strip(), inc.get('status', '')),
                        url=inc.get('shortlink') or '',
                        extra={'impact': inc.get('impact', ''),
                               'components': [c.get('name', '') for c in inc.get('components') or []]}))
    return out
