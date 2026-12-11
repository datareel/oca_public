# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""reader.py without a database file: one object's block decoded (every member type), the commit block, the export's
number and string forms. Reading whole PROD days (with the datareel module) against oca_prod's own text exports is
oca_prod's automate/tests/db_reader_parity.py."""

import math
import struct
import tempfile
import unittest
import zlib
from pathlib import Path

from oca_db import reader, spec


def block(cid, seq, members, parent=0, nxt=0, first=0, last=0):
    """An object's block as oca_prod writes it: gxObjectHeader, ObjLinks, the body (padded to its capacity)."""
    body = struct.pack('<H', 1)
    for t, v in members:
        if t == 'i64':
            body += struct.pack('<q', v)
        elif t == 'f64':
            body += struct.pack('<d', v)
        elif t == 'string':
            b = v.encode()
            body += struct.pack('<I', len(b)) + b
        elif t == 'list':
            body += struct.pack('<I', len(v)) + b''.join(struct.pack('<I', len(x.encode())) + x.encode() for x in v)
        elif t == 'numbers':
            body += struct.pack('<I', len(v)) + struct.pack('<%dd' % len(v), *v)
    cap = len(body) + 16
    links = reader.LINKS.pack(reader.LINKS_MAGIC, 1, 150, 0, zlib.crc32(body), len(body), cap, 0, parent, nxt, first, last)
    return reader.HEAD.pack(cid, seq) + links + body + b'\0' * (cap - len(body))


class ReaderTest(unittest.TestCase):
    def market_day(self, **kw):
        c = spec.CLASSES['MarketDay']
        vals = [('string', 'market:2026-11-19'), ('i64', 1795064400000000), ('i64', 150), ('string', ''), ('i64', -1),
                ('string', '2026-11-19'), ('i64', 0), ('i64', 406), ('string', 'bar cache'), ('string', 'The day.')]
        return block(c.id, 1, vals, **kw)

    def test_decode(self):
        o = reader.decode(self.market_day(first=900))
        self.assertEqual((o['class'], o['event_id'], o['node'], o['weekend'], o['products'], o['narrative']),
                         ('MarketDay', 'market:2026-11-19', 150, 0, 406, 'The day.'))
        self.assertEqual(o['_links']['first_child'], 900)
        c = spec.CLASSES['CandleSet']
        vals = [('string', 'e'), ('i64', 1), ('i64', 150), ('string', ''), ('i64', -1), ('string', 'BTC-USD'),
                ('string', 'ONE_HOUR'), ('string', 'coinbase')] + [('numbers', [1.5, float('nan')])] * 6 + [('string', 'n')]
        o = reader.decode(block(c.id, 3, vals))
        self.assertEqual(o['start'][0], 1.5)
        self.assertTrue(math.isnan(o['volume'][1]))

    def test_bad_blocks(self):
        b = bytearray(self.market_day())
        b[reader.HEAD.size + reader.LINKS.size + 5] ^= 0xff          # a body byte
        with self.assertRaises(reader.DbError):
            reader.decode(bytes(b))
        with self.assertRaises(reader.DbError):
            reader.decode(reader.HEAD.pack(9999, 1) + self.market_day()[reader.HEAD.size:])   # unknown class

    def test_commit(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / 'commit.bin'
            p.write_bytes(reader.COMMIT.pack(reader.COMMIT_MAGIC, 1, 4, 10, 10, 4096, 5, 77, b'2026-11-19', 648)
                          + b'\0' * 100)
            c = reader.commit_of(p)
            self.assertEqual((c['generation'], c['objects'], c['gxd_eof'], c['day'], c['root']), (4, 10, 4096, '2026-11-19', 648))
            p.write_bytes(b'\0' * 64)
            with self.assertRaises(reader.DbError):
                reader.commit_of(p)

    def test_export_forms(self):
        self.assertEqual(reader._g17(102.15), '102.15000000000001')
        self.assertEqual(reader._g17(float('nan')), 'nan')
        self.assertEqual(reader._g17(-6.5587266739846299), '-6.5587266739846299')
        self.assertEqual(reader._quote('a"b\\c\nd'), '"a\\"b\\\\c\\nd"')

    def test_days_and_missing(self):
        with tempfile.TemporaryDirectory() as d:
            (Path(d) / 'db' / 'market' / 'oodb' / '2026' / '11' / '19').mkdir(parents=True)
            self.assertEqual(reader.days(d, 'market'), [])
            (Path(d) / 'db' / 'market' / 'oodb' / '2026' / '11' / '19' / 'objects.gxd').write_bytes(b'')
            self.assertEqual(reader.days(d, 'market'), ['2026-11-19'])
            with self.assertRaises(reader.DbError):
                reader.Day(d, 'market', '2026-11-20')


if __name__ == '__main__':
    unittest.main()
