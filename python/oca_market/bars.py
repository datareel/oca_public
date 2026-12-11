# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The bar store: candles cached by OCA day, so a model asks for 30 days of hourly bars and only the missing days
are fetched. The cache is temporary (var/, not backed up); the durable copy is oca_prod's Market DB.

  $OCA_DATA/var/oca_market/candles/<GRANULARITY>/<YYYY-MM-DD>/<PRODUCT>.jsonl   CANDLE rows of that OCA day
  $OCA_DATA/var/oca_market/books/<YYYY-MM-DD>/<PRODUCT>.jsonl                   BOOK rows, appended
  $OCA_DATA/var/oca_market/products/<YYYY-MM-DD>.jsonl                          PRODUCT rows of each snapshot, appended

oca_prod's `oca_market_db --import-cache` reads these folders into the Market DB (CoinDay, CandleSet, BookSnapshot).

A day file is written whole (atomic rename) and only once the OCA day is over, so a cached day is complete; the
current day is always fetched fresh. JSON keys and their order are oca_apis.records.CANDLE / BOOK.
"""

import datetime
import json
import os
import tempfile

from oca_apis import records
from oca_common import clock, paths

UTC = datetime.timezone.utc


def root(env=None):
    return os.path.join(paths.folder('var', env), 'oca_market')


def _parse(ts):
    return datetime.datetime.strptime(ts, '%Y-%m-%dT%H:%M:%SZ').replace(tzinfo=UTC)


def _write_lines(path, rows):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix='.', suffix='.tmp', dir=os.path.dirname(path))
    with os.fdopen(fd, 'w', encoding='utf-8') as f:
        for r in rows:
            f.write(json.dumps(r, allow_nan=True) + '\n')
    os.replace(tmp, path)


def _read_lines(path):
    with open(path, encoding='utf-8') as f:
        return [json.loads(line) for line in f if line.strip()]


class BarStore:
    def __init__(self, market, env=None, now=None):
        """market: an oca_apis.providers.registry.MarketData (or anything with .candles and .book)."""
        self.market = market
        self.env = env
        self.now = now or (lambda: datetime.datetime.now(UTC))

    def day_file(self, product_id, granularity, day):
        return os.path.join(root(self.env), 'candles', granularity.upper(), day.isoformat(), product_id + '.jsonl')

    def candles(self, product_id, granularity, start, end):
        """CANDLE rows with start in [start, end), oldest first: cached whole days + fetched missing days.
        Missing past days next to each other are fetched in one range (one provider call, split by day here), so
        a first 30 day fill costs about as many requests as a plain fetch."""
        today = clock.oca_day(self.now())
        days = []
        day = clock.oca_day(start)
        last = clock.oca_day(end - datetime.timedelta(microseconds=1))
        while day <= last:
            days.append(day)
            day += datetime.timedelta(days=1)
        by_day = {}
        missing = []
        for d in days:
            path = self.day_file(product_id, granularity, d)
            if d < today and os.path.exists(path):
                by_day[d] = _read_lines(path)
            else:
                missing.append(d)
        # contiguous runs of missing days -> one fetch each
        runs = []
        for d in missing:
            if runs and (d - runs[-1][-1]).days == 1:
                runs[-1].append(d)
            else:
                runs.append([d])
        for run in runs:
            r0 = clock.day_bounds(run[0])[0]
            r1 = min(clock.day_bounds(run[-1])[1], self.now())
            rows = self.market.candles(product_id, granularity, r0, r1) if r0 < r1 else []
            for d in run:
                d0, d1 = clock.day_bounds(d)
                by_day[d] = [r for r in rows if d0 <= _parse(r['start']) < d1]
                if d < today and by_day[d]:
                    _write_lines(self.day_file(product_id, granularity, d), by_day[d])
        out = []
        for d in days:
            d0, d1 = clock.day_bounds(d)
            lo, hi = max(start, d0), min(end, d1)
            out.extend(r for r in by_day.get(d, []) if lo <= _parse(r['start']) < hi)
        return out

    def save_book(self, book):
        """Append one BOOK row to its OCA day file (books are snapshots; the virtual broker replays them)."""
        when = _parse(book['time'][:19] + 'Z') if book.get('time') else self.now()
        path = os.path.join(root(self.env), 'books', clock.oca_day(when).isoformat(), book['product_id'] + '.jsonl')
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'a', encoding='utf-8') as f:
            f.write(json.dumps(records.ordered(book, records.BOOK), allow_nan=True) + '\n')
        return path

    def save_products(self, rows):
        """Append one snapshot's PRODUCT rows to the OCA day file of their timestamp (CoinDay's product facts)."""
        if not rows:
            return None
        stamp = rows[0].get('timestamp_utc')
        when = _parse(stamp) if stamp else self.now()
        path = os.path.join(root(self.env), 'products', clock.oca_day(when).isoformat() + '.jsonl')
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, 'a', encoding='utf-8') as f:
            for r in rows:
                f.write(json.dumps(records.ordered(r, records.PRODUCT), allow_nan=True) + '\n')
        return path

    def products(self, day):
        path = os.path.join(root(self.env), 'products', day.isoformat() + '.jsonl')
        return _read_lines(path) if os.path.exists(path) else []

    def books(self, product_id, day):
        path = os.path.join(root(self.env), 'books', day.isoformat(), product_id + '.jsonl')
        return _read_lines(path) if os.path.exists(path) else []


def to_frame(rows):
    """CANDLE rows as a pandas table with a UTC `start` column (peak_hours and the models use pandas)."""
    import pandas as pd
    df = pd.DataFrame(rows, columns=records.CANDLE)
    df['start'] = pd.to_datetime(df['start'], utc=True)
    return df
