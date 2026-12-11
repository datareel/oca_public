# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Read the OCA object databases from Python (owner 11/20: "DataReel 7.5 beta now has a python PIP for the OODB ... so it
stays all python for the DEV database code"): oca_prod's day stores ($OCA_DATA/db/<database>/oodb/YYYY/MM/DD/,
cpp/oca_db/FORMAT.md) read with the `datareel` module (DataReel 7.5 beta, read only), no C++ helper and no export file
in between. DEV reads PROD's databases and never writes them (flags/dev_databases readonly).

    Day(root, 'market', '2026-11-19')        one day: .objects (tree order), .get(event_id), .of_class('CoinDay'),
                                             .of_product('BTC-USD'), .children(obj), .export_text()
    days(root, 'market')                     the days a database holds, oldest first
    python3 -m oca_db read market 2026-11-19 [--class C] [--product P] [--export]

An object is a dict in oca_public's JSONL shape (oca_db/spec.py): class, event_id, parent (the parent's event id),
time_us, node, src, src_off, the class's members, narrative; plus '_addr', '_seq', '_lid'. A day being written (today)
is read like oca_prod's own readers do: only what commit.bin says is committed, retried while a batch is writing.
export_text() is the day's text export, byte for byte what oca_prod writes (automate/tests test_reader.py proves it on
PROD's own exports).
"""

from __future__ import annotations

import math
import os
import struct
import time
import zlib
from pathlib import Path

from . import spec

HEAD = struct.Struct('<QQ')                         # gxObjectHeader (64-bit engine): class id, object id (= seq)
LINKS = struct.Struct('<IHBBIIIIqqqq')              # ObjLinks, 56 bytes
LINKS_MAGIC = 0x4F4E434F                            # 'OCNO'
COMMIT = struct.Struct('<IIQQQqqi12sq')             # commit.bin's DayCommit
COMMIT_MAGIC = 0x434E434F                           # 'OCNC'
BY_ID = {c.id: c for c in spec.CLASSES.values()}
TYPES_BODY = {'node': 'i64'}                         # in the body the node is a number (oca_public JSONL: a string)


class DbError(RuntimeError):
    pass


def _datareel():
    try:
        import datareel
    except ImportError as error:                    # pragma: no cover - the wheel is a DEV requirement
        raise DbError('the datareel module (DataReel 7.5.2 or later) is not installed: pip install the datareel-7.5.2 wheel') from error
    return datareel


def db_root(root, database) -> Path:
    return Path(root) / 'db' / database / 'oodb'


def days(root, database) -> list:
    base = db_root(root, database)
    out = []
    if base.is_dir():
        for p in sorted(base.glob('[0-9][0-9][0-9][0-9]/[0-9][0-9]/[0-9][0-9]')):
            if (p / 'objects.gxd').exists():
                out.append('%s-%s-%s' % (p.parent.parent.name, p.parent.name, p.name))
    return out


def commit_of(path: Path) -> dict:
    try:
        with open(path, 'rb') as f:
            b = f.read(COMMIT.size)
    except OSError as error:                        # a day being made: no commit block yet
        raise DbError('%s: no commit block (%s)' % (path, error.strerror)) from error
    if len(b) < COMMIT.size:
        raise DbError('%s: no commit block' % path)
    magic, version, gen, objects, last_seq, gxd_eof, heartbeat_us, pid, day, root = COMMIT.unpack(b)
    if magic != COMMIT_MAGIC:
        raise DbError('%s: no commit block' % path)
    return {'generation': gen, 'objects': objects, 'last_seq': last_seq, 'gxd_eof': gxd_eof, 'heartbeat_us': heartbeat_us,
            'writer_pid': pid, 'day': day.split(b'\0')[0].decode(), 'root': root}


class _Body:
    def __init__(self, b: bytes):
        self.b, self.pos = b, 0

    def take(self, n):
        if self.pos + n > len(self.b):
            raise DbError('object body is short')
        v = self.b[self.pos:self.pos + n]
        self.pos += n
        return v

    def i64(self):
        return struct.unpack('<q', self.take(8))[0]

    def f64(self):
        return struct.unpack('<d', self.take(8))[0]

    def u32(self):
        return struct.unpack('<I', self.take(4))[0]

    def str(self):
        return self.take(self.u32()).decode('utf-8', 'surrogateescape')

    def strs(self):
        n = self.u32()
        if n > len(self.b):
            raise DbError('object list is too long')
        return [self.str() for _ in range(n)]

    def f64s(self):
        n = self.u32()
        if n * 8 > len(self.b):
            raise DbError('object number list is too long')
        return list(struct.unpack('<%dd' % n, self.take(8 * n)))

    def ref(self):
        return (self.i64(), self.str())


def _members(cls):
    return [('event_id', 'string')] + [(m, TYPES_BODY.get(m, t)) for m, t in spec.COMMON] + list(cls.members) + \
        [('narrative', 'string')]


def decode(block: bytes) -> dict:
    """One object's block (gxObjectHeader, ObjLinks, body) as a dict, with '_links'."""
    cid, seq = HEAD.unpack_from(block)
    (magic, version, node, _pad, crc, body_len, body_cap, _pad2, parent, nxt, first, last) = LINKS.unpack_from(block, HEAD.size)
    if magic != LINKS_MAGIC or body_len > body_cap:
        raise DbError('bad object at this address')
    start = HEAD.size + LINKS.size
    body = block[start:start + body_len]
    if len(body) != body_len or zlib.crc32(body) != crc:
        raise DbError('object checksum')
    cls = BY_ID.get(cid)
    if cls is None:
        raise DbError('unknown class id %d' % cid)
    r = _Body(body)
    ver = struct.unpack('<H', r.take(2))[0]
    if ver != 1:
        raise DbError('object body version %d' % ver)
    out = {'class': cls.name, '_seq': seq, '_version': ver,
           '_links': {'parent': parent, 'next': nxt, 'first_child': first, 'last_child': last}}
    for name, t in _members(cls):
        if t in ('i64', 'flag'):
            out[name] = r.i64()
        elif t == 'f64':
            out[name] = r.f64()
        elif t == 'string':
            out[name] = r.str()
        elif t == 'list':
            out[name] = r.strs()
        elif t == 'numbers':
            out[name] = r.f64s()
        elif t == 'reference':
            out[name] = r.ref()
    return out


class Day:
    """One day of one database, read only (the datareel module's BlockFile)."""

    def __init__(self, root, database: str, day: str, tries: int = 200):
        self.root, self.database, self.day = Path(root), database, day
        self.dir = db_root(root, database) / day[:4] / day[5:7] / day[8:10]
        if not (self.dir / 'objects.gxd').exists():
            raise DbError('no %s database day %s in %s' % (database, day, self.dir))
        dr = _datareel()
        last_error = None
        for _ in range(tries):
            try:
                c = commit_of(self.dir / 'commit.bin')
            except DbError as error:
                last_error = error
                time.sleep(0.01)
                continue
            if c['generation'] & 1:                 # a batch is writing: wait for it
                time.sleep(0.01)
                continue
            try:
                objs = self._read(dr, c)
            except (dr.Error, DbError, OSError) as error:   # a block half written past the commit: read again
                last_error = error
                time.sleep(0.01)
                continue
            try:
                same = commit_of(self.dir / 'commit.bin')['generation'] == c['generation']
            except DbError:
                same = False
            if same:
                self.commit = c
                self.objects = objs
                break
        else:
            raise DbError('%s %s: no consistent read (%s)' % (database, day, last_error or 'a writer kept writing'))
        self.by_event = {o['event_id']: o for o in self.objects}

    def _read(self, dr, c) -> list:
        by_addr = {}
        with dr.BlockFile(str(self.dir / 'objects.gxd')) as f:
            for a in f.addresses():
                if a >= c['gxd_eof']:
                    break
                by_addr[a] = (a, f.read(a))
        # preorder walk from the root, as oca_prod's DayStore::walk (a reader stops at what is not committed)
        out = []

        def walk(at, depth):
            while at:
                if at not in by_addr:
                    return
                o = decode(by_addr[at][1])
                if o['_seq'] > c['last_seq']:
                    return
                o['_addr'] = at
                out.append(o)
                if o['_links']['first_child']:
                    walk(o['_links']['first_child'], depth + 1)
                at = 0 if depth == 0 else o['_links']['next']
        walk(c['root'], 0)
        lid = {o['_addr']: i + 1 for i, o in enumerate(out)}
        event_at = {o['_addr']: o['event_id'] for o in out}
        for o in out:
            o['_lid'] = lid[o['_addr']]
            p = o['_links']['parent']
            o['parent'] = event_at.get(p) if p else None
        self._lid = lid
        return out

    # ---- finding ----

    def get(self, event_id):
        return self.by_event.get(event_id)

    def of_class(self, name):
        return [o for o in self.objects if o['class'] == name]

    def of_product(self, product):
        return [o for o in self.objects if o.get('product_id') == product or product in (o.get('products') or [])]

    def children(self, obj):
        return [o for o in self.objects if o['_links']['parent'] == obj['_addr']]

    def stats(self) -> dict:
        out = {}
        for o in self.objects:
            out[o['class']] = out.get(o['class'], 0) + 1
        return out

    def rows(self, name):
        """A class's objects as plain rows (the members only, JSONL names)."""
        keys = spec.CLASSES[name].keys()
        return [{k: o.get(k) for k in keys} for o in self.of_class(name)]

    # ---- the text export (oca_prod's export_text, byte for byte) ----

    def export_text(self) -> str:
        lines = []
        for o in self.objects:
            cls = spec.CLASSES[o['class']]
            parts = []
            for name, t in _members(cls):
                v = o[name]
                if t in ('i64', 'flag'):
                    s = str(v)
                elif t == 'f64':
                    s = _g17(v)
                elif t == 'string':
                    s = _quote(v)
                elif t == 'list':
                    s = '[' + ','.join(_quote(x) for x in v) + ']'
                elif t == 'numbers':
                    s = '[' + ','.join(_g17(x) for x in v) + ']'
                else:                                   # reference: a local id, else @event id, '-' when empty
                    addr, rid = v
                    if not addr and not rid:
                        s = '-'
                    else:
                        s = str(self._lid[addr]) if addr and addr in self._lid else '@' + rid
                parts.append('%s=%s' % (name, s))
            p = o['_links']['parent']
            lines.append('%d %d %s v=%d %s' % (o['_lid'], self._lid.get(p, 0), o['class'], o['_version'], ' '.join(parts)))
        text = '# oca-db-export 1 database=%s day=%s objects=%d\n' % (self.database, self.day, len(lines))
        text += ''.join(line + '\n' for line in lines)
        crc = zlib.crc32(text.encode('utf-8', 'surrogateescape'))
        return text + '# checksum crc32=%08x lines=%d\n' % (crc, len(lines))


def _g17(v: float) -> str:
    if math.isnan(v):
        return '-nan' if math.copysign(1.0, v) < 0 else 'nan'
    if math.isinf(v):
        return 'inf' if v > 0 else '-inf'
    return '%.17g' % v


def _quote(s: str) -> str:
    return '"' + s.replace('\\', '\\\\').replace('"', '\\"').replace('\t', '\\t').replace('\n', '\\n').replace('\r', '\\r') + '"'


def export_path(root, database, day) -> Path:
    return Path(root) / 'db' / database / 'export' / day[:4] / day[5:7] / (day[8:10] + '.txt')


def data_root(env=None) -> str:
    """The databases DEV reads: PROD's (the main root), as flags/dev_databases says (readonly by default)."""
    from oca_common import flags
    return flags.main_root(env if env is not None else os.environ)
