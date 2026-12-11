# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
JSON over HTTPS for every OCA API, standard library only.

  get_json(url, params, headers)   GET, parse JSON; retries 429 / 5xx / network errors with a growing wait
  RateBudget(per_second, burst)     a token bucket per host: callers wait instead of being rate limited

Errors carry a class the traders and the virtual broker share (HttpError.kind):
  'rate_limit' (429), 'timeout', 'network', 'server' (5xx), 'client' (other 4xx), 'parse'
Logs and errors name the host only: never the full URL (a query could hold a key) and never a header.

IPv4 first: on the workstation every AAAA lookup waits 5 seconds to time out, which made each request ~5 s. Connections
resolve IPv4 addresses only unless OCA_HTTP_IPV6=1 (the same switch as oca_prod's client); nothing on the system changes.
"""

import http.client
import json
import logging
import os
import socket
import ssl
import threading
import time
import urllib.error
import urllib.parse
import urllib.request

log = logging.getLogger(__name__)

USER_AGENT = 'OCA/2 (Open Crypto Analysis)'


def _ipv4_connection(address, timeout=socket._GLOBAL_DEFAULT_TIMEOUT, source_address=None, *args, **kw):
    """socket.create_connection over IPv4 addresses only (no AAAA lookup)."""
    host, port = address
    err = None
    for family, kind, proto, _, sockaddr in socket.getaddrinfo(host, port, socket.AF_INET, socket.SOCK_STREAM):
        sock = None
        try:
            sock = socket.socket(family, kind, proto)
            if timeout is not socket._GLOBAL_DEFAULT_TIMEOUT:
                sock.settimeout(timeout)
            if source_address:
                sock.bind(source_address)
            sock.connect(sockaddr)
            return sock
        except OSError as e:
            err = e
            if sock is not None:
                sock.close()
    raise err or OSError('no IPv4 address for %s' % host)


class _HTTPS4(http.client.HTTPSConnection):
    def __init__(self, *a, **kw):
        super().__init__(*a, **kw)
        self._create_connection = _ipv4_connection


class _Handler4(urllib.request.HTTPSHandler):
    def https_open(self, req):
        return self.do_open(_HTTPS4, req, context=ssl.create_default_context())


_opener4 = None


def default_opener():
    """urlopen, IPv4 only unless OCA_HTTP_IPV6=1."""
    global _opener4
    if os.environ.get('OCA_HTTP_IPV6', '') == '1':
        return urllib.request.urlopen
    if _opener4 is None:
        _opener4 = urllib.request.build_opener(_Handler4()).open
    return _opener4


class HttpError(RuntimeError):
    def __init__(self, host, kind, detail='', status=None):
        super().__init__('%s: %s%s' % (host, kind, (' (%s)' % detail) if detail else ''))
        self.host, self.kind, self.status = host, kind, status


class RateBudget:
    """Token bucket: `per_second` requests a second on average, `burst` at once. Thread safe."""

    def __init__(self, per_second, burst=None, clock=time.monotonic, sleep=time.sleep):
        self.rate = float(per_second)
        self.capacity = float(burst or max(1.0, per_second))
        self.tokens = self.capacity
        self.clock, self.sleep = clock, sleep
        self.last = clock()
        self.lock = threading.Lock()

    def take(self):
        """Wait until a request may go; returns the seconds waited."""
        with self.lock:
            now = self.clock()
            self.tokens = min(self.capacity, self.tokens + (now - self.last) * self.rate)
            self.last = now
            if self.tokens >= 1:
                self.tokens -= 1
                return 0.0
            wait = (1 - self.tokens) / self.rate
            self.tokens = 0.0
            self.last = now + wait
        self.sleep(wait)
        return wait


_budgets = {}
_budgets_lock = threading.Lock()


def budget(host, per_second=None, burst=None):
    """The shared budget of a host (made on first use; per_second None = no budget)."""
    with _budgets_lock:
        b = _budgets.get(host)
        if b is None and per_second:
            b = _budgets[host] = RateBudget(per_second, burst)
        return b


def _classify(err):
    if isinstance(err, urllib.error.HTTPError):
        if err.code == 429:
            return 'rate_limit', err.code
        return ('server' if err.code >= 500 else 'client'), err.code
    if isinstance(err, (socket.timeout, TimeoutError)):
        return 'timeout', None
    if isinstance(err, urllib.error.URLError) and isinstance(getattr(err, 'reason', None), socket.timeout):
        return 'timeout', None
    if isinstance(err, ValueError):
        return 'parse', None
    return 'network', None


def get_json(url, params=None, headers=None, timeout=20, retries=2, retry_wait=2.0,
             sleep=time.sleep, opener=None, rate=None):
    """GET url and return the parsed JSON. Raises HttpError after the retries. `opener` is for tests."""
    if params:
        url = url + ('&' if '?' in url else '?') + urllib.parse.urlencode(params)
    host = urllib.parse.urlsplit(url).netloc
    hdrs = {'User-Agent': USER_AGENT, 'Accept': 'application/json'}
    hdrs.update(headers or {})
    open_ = opener or default_opener()
    kind, status = 'network', None
    for attempt in range(retries + 1):
        if rate is not None:
            rate.take()
        try:
            with open_(urllib.request.Request(url, headers=hdrs), timeout=timeout) as resp:
                return json.loads(resp.read().decode('utf-8'))
        except (urllib.error.URLError, socket.timeout, TimeoutError, ValueError, OSError) as e:
            kind, status = _classify(e)
            if kind in ('client', 'parse'):
                break
        if attempt < retries:
            wait = retry_wait * (2 ** attempt)
            log.info('%s: %s, retry in %.0fs', host, kind, wait)
            sleep(wait)
    raise HttpError(host, kind, 'HTTP %s' % status if status else '', status)
