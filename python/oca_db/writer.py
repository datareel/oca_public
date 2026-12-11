# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Write the OCA object databases from Python (owner 11/20: "... so it stays all python for the DEV database code"): a
day store ($OCA_DATA/db/<database>/oodb/YYYY/MM/DD/, oca_prod's cpp/oca_db/FORMAT.md) made and filled with the
`datareel` module (DataReel 7.5 beta 2 or later: Database, BTree, Journal), the same files oca_prod's C++ DayStore
writes, so either side reads the other's days (automate/tests db_writer_parity.py in oca_prod proves it).

    DayWriter(dir, day, database)       open (or make) a day for writing; .append(row, parent_addr), .commit()
    import_text(writer, text)           a day rebuilt from its text export (oca_db --import)
    import_jsonl(writer, lines, name)   a day filled from oca_public's JSONL feed (oca_db --import-jsonl)
    python3 -m oca_db import EXPORT [--root DBDIR]
    python3 -m oca_db import-feed DATABASE --day D [--file F] [--root DBDIR]

The files: objects.gxd (the objects; the DayHead in its 512-byte static area), by_event / by_product / by_class.btx
(48-byte keys, format version 2: 40 bytes compared as bytes, the object's address as the value), day.jnl (one batch
= one journal transaction over the data file and the three indexes) and commit.bin (the seqlock block readers check).

The DayHead lives in the 512-byte static area (DataReel 7.5b3.post1: Database(static_size=), read_static,
write_static), written inside each batch's journal transaction as the C++ writer does. A head behind its data (a day
from a writer older than post1) is found at open from the by_class index (every object has one key there) and moved
forward.

One thing differs from the C++ writer, invisible to readers:
  - The body space reserved for a class oca_prod writes by hand (market) uses the schema rule (a quarter more plus
    512 bytes). The export, the master copy, is the same either way.
"""

from __future__ import annotations

import fcntl
import json
import math
import mmap
import os
import struct
import time
import zlib
from pathlib import Path

from . import reader, spec

DB_VERSION = 2
HEAD_MAGIC = 0x484E434F                              # 'OCNH'
DAYHEAD = struct.Struct('<IIQQq12s24s')               # magic, version, objects, last_seq, root, day, database
STATIC_SIZE = 512
FILE_HEADER = 104                                     # the gxDatabase file header (64-bit engine)
HEAD_AT = STATIC_SIZE                                 # gxDatabase::StaticArea() (hs_fptr - header size)
HEAD_STATIC = HEAD_AT - FILE_HEADER                   # the same place as a read_static / write_static offset
KEY_BYTES = 40
ORDER = 64
INDEXES = ('by_event', 'by_product', 'by_class')
PRODUCT_KEY_MAX = 16
OBJ_HEAD = reader.HEAD.size                           # 16
OFF_NEXT = OBJ_HEAD + 32                              # ObjLinks.next
OFF_FIRST = OBJ_HEAD + 40
OFF_LAST = OBJ_HEAD + 48
TYPE_CODES = {'i64': 'i', 'flag': 'b', 'f64': 'f', 'string': 's', 'list': 'l', 'numbers': 'n', 'reference': 'r'}


class WriteError(RuntimeError):
    pass


def fnv64(s: str) -> int:
    h = 1469598103934665603
    for c in s.encode('utf-8', 'surrogateescape'):
        h ^= c
        h = (h * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return h


def node_id(node: str) -> int:
    return 1 if not node else fnv64(node) % 255 + 1


def _key(prefix: bytes, event_us: int, seq: int, subject: int = 0) -> bytes:
    return (prefix.ljust(16, b'\0') + struct.pack('>Q', (event_us & 0xFFFFFFFFFFFFFFFF) ^ 0x8000000000000000) +
            struct.pack('>Q', seq) + bytes([subject & 0xFF]) + b'\0' * 7)


def _b(s: str) -> bytes:
    return s.encode('utf-8', 'surrogateescape')


def _members(cls):
    return reader._members(cls)


def defaults(cls) -> dict:
    """A new object's members before a feed or an export sets them (oca_prod's GenericObject and Object)."""
    out = {'event_id': '', 'time_us': 0, 'node': 0, 'src': '', 'src_off': -1, 'narrative': ''}
    for m, t in cls.members:
        out[m] = {'f64': float('nan'), 'i64': -1, 'flag': -1, 'string': '', 'list': [], 'numbers': [],
                  'reference': (0, '')}[t]
    return out


def encode(cls, o: dict, version: int = 1) -> bytes:
    out = [struct.pack('<H', version)]
    for name, t in _members(cls):
        v = o[name]
        if t in ('i64', 'flag'):
            out.append(struct.pack('<q', v))
        elif t == 'f64':
            out.append(struct.pack('<d', v))
        elif t == 'string':
            b = _b(v)
            out.append(struct.pack('<I', len(b)) + b)
        elif t == 'list':
            out.append(struct.pack('<I', len(v)))
            for s in v:
                b = _b(s)
                out.append(struct.pack('<I', len(b)) + b)
        elif t == 'numbers':
            out.append(struct.pack('<I%dd' % len(v), len(v), *v))
        elif t == 'reference':
            addr, rid = v
            b = _b(rid)
            out.append(struct.pack('<qI', addr, len(b)) + b)
    return b''.join(out)


def narrate(cls, o: dict) -> str:
    """oca_prod's GenericObject::narrate: the class, then up to 12 members that carry a value."""
    words, shown = cls.name, 0
    for name, t in cls.members:
        if shown >= 12:
            break
        x = o[name]
        v = ''
        if t == 'i64':
            v = str(x) if x >= 0 else ''
        elif t == 'flag':
            v = ('yes' if x else 'no') if x >= 0 else ''
        elif t == 'f64':
            v = '' if math.isnan(x) else '%.6g' % x
        elif t == 'string':
            b = _b(x)
            v = (b[:77] + b'...').decode('utf-8', 'surrogateescape') if len(b) > 80 else x
        elif t == 'list':
            v = ', '.join(x[:4])
        elif t == 'reference':
            v = x[1]
        if not v:
            continue
        words += (', ' if shown else ': ') + name + ' ' + v
        shown += 1
    return words + '.'


def products_of(cls, o: dict) -> list:
    """The by_product keys (GenericObject::keys): product_id, then each coin of a products list."""
    out = []
    if 'product_id' in cls.types and o.get('product_id'):
        out.append(o['product_id'])
    if cls.types.get('products') == 'list':
        for x in o.get('products') or []:
            if x and x not in out:
                out.append(x)
    return out


class DayWriter:
    """One day of one database, open for writing. Batches: the first write begins one, commit() ends it."""

    def __init__(self, day_dir, day: str, database: str, node: str = '', journal: bool = True):
        self.dir, self.day, self.database = Path(day_dir), day, database
        self.node = node_id(node) if isinstance(node, str) else int(node)
        self.dr = reader._datareel()
        if not hasattr(self.dr, 'Journal') or not hasattr(self.dr.Database, 'write_static'):
            raise WriteError('the datareel module cannot write day stores: DataReel 7.5b3.post1 or later is needed')
        self.dir.mkdir(parents=True, exist_ok=True)
        gxd = self.dir / 'objects.gxd'
        fresh = not gxd.exists()
        if not fresh:
            for n in INDEXES:
                if not (self.dir / (n + '.btx')).exists():
                    raise WriteError('%s.btx is missing: make the day again (--import from its export)' % n)
        # the journal first: its open replays committed transactions into the files
        self.jrnl = self.dr.Journal(str(self.dir / 'day.jnl')) if journal else None
        if fresh:
            self.db = self.dr.Database(str(gxd), create=True, static_size=STATIC_SIZE)
            self.db.write_static(DAYHEAD.pack(HEAD_MAGIC, DB_VERSION, 0, 0, 0, _b(day), _b(database)), HEAD_STATIC)
            self.db.sync()
        else:
            self.db = self.dr.Database(str(gxd))
            if self.db.static_size != STATIC_SIZE:
                raise WriteError('%s: a static area of %d bytes, not %d' % (gxd, self.db.static_size, STATIC_SIZE))
        self.ix = [self.dr.BTree(str(self.dir / (n + '.btx')), KEY_BYTES, create=fresh, order=ORDER) for n in INDEXES]
        if self.jrnl is not None:
            self.jrnl.attach(self.db)
            for b in self.ix:
                self.jrnl.attach(b)
        self.fd = os.open(str(gxd), os.O_RDONLY)          # the file header's end of file, for commit.bin
        self.dirty = False
        self.head = self._read_head()
        if self.head['version'] < DB_VERSION:
            self.close()
            raise WriteError('the day is format version %d (an older index key): rebuild it from its export'
                             % self.head['version'])
        self._commit_open()
        self.repaired = self._repair()
        self.seq, self.objects, self.root = self.head['last_seq'], self.head['objects'], self.head['root']
        self.dirty = False
        self.by_event = {}

    # ---- the files ----

    def _read_head(self) -> dict:
        b = self.db.read_static(HEAD_STATIC, DAYHEAD.size)
        magic, version, objects, last_seq, root, day, database = DAYHEAD.unpack(b)
        if magic != HEAD_MAGIC:
            raise WriteError('%s: no day head' % self.dir)
        return {'version': version, 'objects': objects, 'last_seq': last_seq, 'root': root}

    def _write_head(self, b: bytes):
        """The DayHead into the static area: inside the open batch's transaction, or a transaction of its own."""
        alone = self.jrnl is not None and not self.dirty
        if alone:
            self.jrnl.begin()
        self.db.write_static(b, HEAD_STATIC)
        self.db.flush()
        if alone:
            self.jrnl.commit(True)
        elif self.jrnl is None:
            self.db.sync()

    def _commit_open(self):
        p = self.dir / 'commit.bin'
        fd = os.open(str(p), os.O_RDWR | os.O_CREAT, 0o644)
        if os.fstat(fd).st_size < 4096:
            os.ftruncate(fd, 4096)
        self.cmap = mmap.mmap(fd, 4096)
        os.close(fd)
        if struct.unpack_from('<I', self.cmap, 0)[0] != reader.COMMIT_MAGIC:
            self.cmap[0:reader.COMMIT.size] = reader.COMMIT.pack(reader.COMMIT_MAGIC, DB_VERSION, 0, 0, 0, 0, 0, 0,
                                                                 _b(self.day), 0)

    def _gen(self) -> int:
        return struct.unpack_from('<Q', self.cmap, 8)[0]

    def _set_gen(self, g: int):
        struct.pack_into('<Q', self.cmap, 8, g)

    def _publish(self, objects, last_seq, root):
        """commit.bin moved to the head (the seqlock: odd while it changes, even after)."""
        if not self._gen() & 1:
            self._set_gen(self._gen() + 1)
        struct.pack_into('<QQqqi', self.cmap, 16, objects, last_seq, self._eof(), int(time.time() * 1e6), os.getpid())
        struct.pack_into('<q', self.cmap, 64, root)
        self._set_gen(self._gen() + 1)
        self.cmap.flush()

    def _eof(self) -> int:
        return struct.unpack('<Q', os.pread(self.fd, 8, 8))[0]

    def _repair(self) -> str:
        """The head behind its data (a day from a writer older than 7.5b3.post1, which wrote the head after the
        journal commit): the head moved to what the by_class index holds. Then commit.bin moved to the head (oca_prod's reconcile)."""
        h = self.head
        rows = self.ix[2].range()
        why = ''
        if len(rows) != h['objects']:
            seqs = [struct.unpack('>Q', k[24:32])[0] for k, _ in rows]
            last = max(seqs) if seqs else 0
            root = h['root']
            if not root and rows:
                cands = []
                for (k, a), s in zip(rows, seqs):
                    links = reader.LINKS.unpack_from(self.db.read(a, OBJ_HEAD + reader.LINKS.size), OBJ_HEAD)
                    if links[8] == 0:
                        cands.append((s, a))
                root = min(cands)[1] if cands else 0
            why = 'day head moved to the indexes: %d objects, seq %d (it said %d, seq %d)' % (
                len(rows), last, h['objects'], h['last_seq'])
            h.update(objects=len(rows), last_seq=last, root=root)
            self._write_head(DAYHEAD.pack(HEAD_MAGIC, DB_VERSION, h['objects'], h['last_seq'], h['root'], _b(self.day),
                                          _b(self.database)))
        c = reader.COMMIT.unpack_from(self.cmap, 0)
        if c[2] & 1 or c[3] != h['objects'] or c[4] != h['last_seq'] or c[9] != h['root']:
            self._publish(h['objects'], h['last_seq'], h['root'])
        return why

    # ---- writing ----

    def begin(self):
        if self.dirty:
            return
        self._set_gen(self._gen() + 1)                 # odd: inside a batch
        self.dirty = True
        if self.jrnl is not None:
            self.jrnl.begin()

    def append(self, cls, o: dict, parent: int = 0, products=None, version: int = 1, words: bool = True) -> int:
        """o (every member of cls, as defaults() makes) as the last child of parent (0: a top level object); its
        event id, class and products indexed. Returns its address."""
        self.begin()
        o = dict(o)
        o['node'] = o['node'] or self.node
        if words and not o['narrative']:
            o['narrative'] = narrate(cls, o)
        self.seq += 1
        seq = self.seq
        body = encode(cls, o, version)
        cap = max(len(body), len(body) * 5 // 4 + 512)
        at = self.db.alloc(OBJ_HEAD + reader.LINKS.size + cap)
        links = reader.LINKS.pack(reader.LINKS_MAGIC, version, o['node'] & 0xFF, 0, zlib.crc32(body), len(body), cap, 0,
                                  parent, 0, 0, 0)
        self.db.write(at, reader.HEAD.pack(cls.id, seq) + links + body.ljust(cap, b'\0'))
        if parent:
            last = struct.unpack('<q', self.db.read(parent, OFF_LAST + 8)[OFF_LAST:OFF_LAST + 8])[0]
            if last:
                self.db.write(last, struct.pack('<q', at), OFF_NEXT)
            else:
                self.db.write(parent, struct.pack('<q', at), OFF_FIRST)
            self.db.write(parent, struct.pack('<q', at), OFF_LAST)
        self.ix[0].insert(_key(struct.pack('>Q', fnv64(o['event_id'])), 0, seq), at)
        for p in (products if products is not None else products_of(cls, o)):
            pb = _b(p)
            if pb and len(pb) <= PRODUCT_KEY_MAX:
                self.ix[1].insert(_key(pb, o['time_us'], seq, cls.id), at)
        self.ix[2].insert(_key(struct.pack('>H', cls.id), o['time_us'], seq), at)
        self.objects += 1
        self.by_event[o['event_id']] = at
        return at

    def rewrite(self, cls, at: int, o: dict, version: int = 1) -> bool:
        """The body again in place (it must fit the object's reserved space); the tree links are kept."""
        self.begin()
        block = self.db.read(at, OBJ_HEAD + reader.LINKS.size)
        f = list(reader.LINKS.unpack_from(block, OBJ_HEAD))
        body = encode(cls, o, version)
        if len(body) > f[6]:
            return False
        f[4], f[5] = zlib.crc32(body), len(body)
        self.db.write(at, block[:OBJ_HEAD] + reader.LINKS.pack(*f) + body.ljust(f[6], b'\0'))
        return True

    def set_root(self, at: int):
        self.begin()
        self.root = at

    def find(self, event_id: str) -> int:
        if event_id in self.by_event:
            return self.by_event[event_id]
        for _, a in self.ix[0].prefix(struct.pack('>Q', fnv64(event_id)).ljust(16, b'\0')):
            try:
                o = reader.decode(self.db.read(a))
            except reader.DbError:
                continue
            if o['event_id'] == event_id:
                self.by_event[event_id] = a
                return a
        return 0

    def commit(self):
        """The batch: data, indexes and the head in one journal transaction, then commit.bin."""
        if not self.dirty:
            return
        self._write_head(DAYHEAD.pack(HEAD_MAGIC, DB_VERSION, self.objects, self.seq, self.root, _b(self.day),
                                      _b(self.database)))
        for b in self.ix:
            b.flush()
        if self.jrnl is not None:
            self.jrnl.commit(True)
        else:
            self.db.sync()
        self._publish(self.objects, self.seq, self.root)
        self.dirty = False

    def rollback(self) -> bool:
        if not self.dirty:
            return True
        if self.jrnl is None:
            return False
        self.jrnl.rollback()
        self.seq, self.objects, self.root = self.head['last_seq'], self.head['objects'], self.head['root']
        self.by_event = {}
        if self._gen() & 1:
            self._set_gen(self._gen() + 1)
        self.dirty = False
        return True

    def close(self):
        if getattr(self, 'dirty', False):
            try:
                self.commit()
            except Exception:                           # noqa: BLE001 - never out of a close: the batch rolled back
                self.rollback()
        if getattr(self, 'jrnl', None) is not None:
            self.jrnl.close()                            # checkpoints, then closes the attached files
            self.jrnl = None
        else:
            for f in [getattr(self, 'db', None)] + list(getattr(self, 'ix', [])):
                if f is not None:
                    try:
                        f.close()
                    except Exception:                    # noqa: BLE001
                        pass
        if getattr(self, 'cmap', None) is not None:
            self.cmap.close()
            self.cmap = None
        if getattr(self, 'fd', None) is not None:
            os.close(self.fd)
            self.fd = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        if exc[0] is not None:
            self.rollback()
        self.close()


# ---- the text export, read back (oca_prod's import_text) ----

def parse_members(s: str) -> dict:
    out, i = {}, 0
    while i < len(s):
        while i < len(s) and s[i] == ' ':
            i += 1
        eq = s.find('=', i)
        if eq < 0:
            break
        name = s[i:eq]
        j, depth, inq = eq + 1, 0, False
        while j < len(s):
            c = s[j]
            if inq:
                if c == '\\':
                    j += 1
                elif c == '"':
                    inq = False
            elif c == '"':
                inq = True
            elif c == '[':
                depth += 1
            elif c == ']':
                depth -= 1
            elif c == ' ' and depth == 0:
                break
            j += 1
        out[name] = s[eq + 1:j]
        i = j
    return out


def unquote(t: str) -> str:
    if len(t) < 2 or t[0] != '"' or t[-1] != '"':
        raise WriteError('not a quoted string: ' + t)
    out, i = [], 1
    while i < len(t) - 1:
        c = t[i]
        if c != '\\':
            out.append(c)
        else:
            i += 1
            n = t[i]
            out.append({'t': '\t', 'n': '\n', 'r': '\r'}.get(n, n))
        i += 1
    return ''.join(out)


def _strtod(s: str) -> float:
    try:
        return float(s)
    except ValueError:
        return float('nan') if 'nan' in s else 0.0


def _text_list(t: str, name: str) -> list:
    if len(t) < 2 or t[0] != '[' or t[-1] != ']':
        raise WriteError('not a list: ' + name)
    out, i = [], 1
    while i < len(t) - 1:
        j = i + 1
        while j < len(t) - 1:
            if t[j] == '\\':
                j += 1
            elif t[j] == '"':
                break
            j += 1
        out.append(unquote(t[i:j + 1]))
        i = j + 1
        if i < len(t) - 1 and t[i] == ',':
            i += 1
    return out


def _text_numbers(t: str, name: str) -> list:
    if len(t) < 2 or t[0] != '[' or t[-1] != ']':
        raise WriteError('not a list: ' + name)
    inner = t[1:-1]
    return [_strtod(x) for x in inner.split(',')] if inner else []


def import_text(w: DayWriter, text: str) -> str:
    """Fills an empty day from its export. Returns '' or why it failed (the caller rolls back)."""
    by_name = {c.name: c for c in spec.CLASSES.values() if c.database == w.database}
    lines = text.split('\n')
    ids = {}
    for line in lines:
        if not line or line[0] == '#':
            continue
        parts = line.split(' ', 4)
        m = parse_members(parts[4] if len(parts) > 4 else '')
        if 'event_id' not in m:
            return 'line %s has no event_id' % parts[0]
        ids[int(parts[0])] = unquote(m['event_id'])
    addrs, forward, body_text = {}, [], []
    n, declared, header, check = 0, 0, False, ''
    for line in lines:
        if line.startswith('# checksum '):
            check = line
            break
        body_text.append(line + '\n')
        if line.startswith('# oca-db-export '):
            header = True
            at = line.find(' objects=')
            if at >= 0:
                declared = int(line[at + 9:].split()[0])
            continue
        if not line or line[0] == '#':
            continue
        lid_s, plid_s, cname, ver, members = (line.split(' ', 4) + [''] * 5)[:5]
        lid, plid = int(lid_s), int(plid_s)
        cls = by_name.get(cname)
        if cls is None:
            return 'line %d: unknown class %s' % (lid, cname)
        try:
            o, fwd = _from_text(cls, parse_members(members), addrs, ids)
        except (WriteError, ValueError, KeyError) as error:
            return 'line %d: %s' % (lid, error)
        version = int(ver[2:]) if ver.startswith('v=') else 1
        parent = addrs.get(plid, 0) if plid else 0
        if plid and not parent:
            return 'line %d: its parent %d is not before it' % (lid, plid)
        at = w.append(cls, o, parent, version=version, words=False)   # the export's words are kept, even none
        if not plid:
            w.set_root(at)
        addrs[lid] = at
        if fwd:
            forward.append((lid, cls, members, at, version))
        n += 1
    if not header:
        return 'no export header'
    if n != declared:
        return 'the header says %d objects, the file has %d' % (declared, n)
    if not check:
        return 'no checksum line (a cut export?)'
    crc = zlib.crc32(_b(''.join(body_text)))
    if 'crc32=%08x' % crc not in check:
        return 'checksum mismatch'
    for lid, cls, members, at, version in forward:
        o, _ = _from_text(cls, parse_members(members), addrs, ids)
        if not w.rewrite(cls, at, o, version):
            return 'forward reference fix: object %d outgrew its space' % lid
    w.commit()
    return ''


def _from_text(cls, m: dict, addrs: dict, ids: dict):
    o, forward = {}, False
    for name, t in _members(cls):
        if name not in m:
            raise WriteError('member %s is missing' % name)
        tok = m[name]
        if t in ('i64', 'flag'):
            o[name] = int(tok)
        elif t == 'f64':
            o[name] = _strtod(tok)
        elif t == 'string':
            o[name] = unquote(tok)
        elif t == 'list':
            o[name] = _text_list(tok, name)
        elif t == 'numbers':
            o[name] = _text_numbers(tok, name)
        elif t == 'reference':
            if tok == '-':
                o[name] = (0, '')
            elif tok.startswith('@'):
                o[name] = (0, tok[1:])
            else:
                lid = int(tok)
                if lid not in ids:
                    raise WriteError('reference to an unknown local id: ' + tok)
                if lid not in addrs:
                    forward = True
                o[name] = (addrs.get(lid, 0), ids[lid])
    return o, forward


# ---- oca_public's JSONL (oca_prod's import_jsonl) ----

def _llround(x: float) -> int:
    return int(math.floor(x + 0.5)) if x >= 0 else -int(math.floor(-x + 0.5))


def _dump(v) -> str:
    return json.dumps(v, separators=(',', ':'), ensure_ascii=False)


def _from_json(cls, j: dict, addrs: dict) -> tuple:
    o = defaults(cls)
    used = set()
    for name, t in _members(cls):
        if name not in j:
            continue
        used.add(name)
        x = j[name]
        if name == 'node':
            if isinstance(x, str):
                o[name] = node_id(x)
            elif isinstance(x, bool):
                o[name] = int(x)
            elif isinstance(x, (int, float)) and not (isinstance(x, float) and not math.isfinite(x)):
                o[name] = x if isinstance(x, int) else _llround(x)
            continue
        if t == 'i64':
            if isinstance(x, bool):
                o[name] = int(x)
            elif isinstance(x, int):
                o[name] = x
            elif isinstance(x, float) and math.isfinite(x):
                o[name] = _llround(x)
        elif t == 'flag':
            if x is None or (isinstance(x, float) and not math.isfinite(x)):
                o[name] = -1
            elif isinstance(x, bool):
                o[name] = int(x)
            elif isinstance(x, (int, float)):
                o[name] = 1 if int(x) else 0
        elif t == 'f64':
            if x is None or isinstance(x, bool):
                o[name] = float('nan') if x is None else o[name]
            elif isinstance(x, (int, float)):
                o[name] = float(x)
            elif isinstance(x, str):
                o[name] = _strtod(x)
        elif t == 'string':
            if isinstance(x, str):
                o[name] = x
            elif x is not None and not (isinstance(x, float) and not math.isfinite(x)):
                o[name] = _dump(x)
        elif t == 'list':
            o[name] = [e if isinstance(e, str) else _dump(e) for e in x] if isinstance(x, list) else []
        elif t == 'numbers':
            o[name] = [float(e) if isinstance(e, (int, float)) and not isinstance(e, bool) else float('nan')
                       for e in x] if isinstance(x, list) else []
        elif t == 'reference':
            if isinstance(x, str) and x:
                o[name] = (addrs.get(x, 0), x)
    return o, used


def import_jsonl(w: DayWriter, lines, src_name: str = '') -> dict:
    """Every line appended (an event id already in the day is skipped). Returns lines / objects / skipped / errors."""
    by_name = {c.name: c for c in spec.CLASSES.values() if c.database == w.database}
    r = {'lines': 0, 'objects': 0, 'skipped': 0, 'errors': []}
    addrs, off = {}, 0
    for raw in lines:
        if isinstance(raw, str):
            raw = _b(raw)
        line = raw.rstrip(b'\n')
        here = off
        off += len(line) + 1
        if not line:
            continue
        r['lines'] += 1

        def err(e):
            if len(r['errors']) < 20:
                r['errors'].append('line %d: %s' % (r['lines'], e))
        try:
            j = json.loads(line.decode('utf-8', 'surrogateescape'))
        except ValueError as error:
            err('not JSON: %s' % error)
            continue
        if not isinstance(j, dict) or not isinstance(j.get('class'), str):
            err('no "class"')
            continue
        cls = by_name.get(j['class'])
        if cls is None:
            err('unknown class ' + j['class'])
            continue
        o, used = _from_json(cls, j, addrs)
        if not o['event_id']:
            err(cls.name + ' has no event_id')
            continue
        extra = [k for k in j if k not in ('class', 'parent') and k not in used]
        if extra:
            err('%s %s: not members of %s: %s' % (cls.name, o['event_id'], cls.name, ' '.join(extra)))
            continue
        have = w.find(o['event_id'])
        if have:
            r['skipped'] += 1
            addrs[o['event_id']] = have
            continue
        parent = 0
        pid = j.get('parent')
        if isinstance(pid, str) and pid:
            parent = addrs.get(pid) or w.find(pid)
            if not parent:
                err('%s: its parent %s is not in the day before it' % (o['event_id'], pid))
                continue
        elif w.root:
            parent = w.root
        if not o['src']:
            o['src'], o['src_off'] = src_name, here
        at = w.append(cls, o, parent)
        if not parent:
            w.set_root(at)
        addrs[o['event_id']] = at
        r['objects'] += 1
    w.commit()
    return r


# ---- the command line's work ----

class WriterLock:
    """The database's writer.lock (oca_prod's lock_writer): one writer at a time, never waited for."""

    def __init__(self, db_root):
        Path(db_root).mkdir(parents=True, exist_ok=True)
        self.f = open(Path(db_root) / 'writer.lock', 'a')
        try:
            fcntl.flock(self.f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except OSError as error:
            self.f.close()
            raise WriteError('%s: another writer holds writer.lock' % db_root) from error

    def close(self):
        self.f.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()


def day_dir(db_root, day) -> Path:
    return Path(db_root) / 'oodb' / day[:4] / day[5:7] / day[8:10]


def import_export_file(db_root, path, database=None, node='') -> str:
    """oca_db --import: a missing day made from its export. Returns the summary line; raises WriteError."""
    text = Path(path).read_bytes().decode('utf-8', 'surrogateescape')
    head = text.split('\n', 1)[0]
    if ' day=' not in head:
        raise WriteError('no day in the export header')
    day = head[head.find(' day=') + 5:][:10]
    db = database or head[head.find(' database=') + 10:].split()[0]
    d = day_dir(db_root, day)
    with WriterLock(db_root):
        if (d / 'objects.gxd').exists():
            raise WriteError('%s exists: an import only builds a missing day' % d)
        w = DayWriter(d, day, db, node)
        why = import_text(w, text)
        if why:
            w.rollback()
            w.close()
            import shutil
            shutil.rmtree(d, ignore_errors=True)
            raise WriteError('import failed: %s (the day was removed)' % why)
        n = w.objects
        w.close()
    return 'imported %d objects into %s' % (n, d)


def import_feed_file(db_root, database, day, path, node='') -> tuple:
    """oca_db --import-jsonl: the feed's new objects appended to the day. Returns (summary, errors)."""
    if not os.path.exists(path):
        return '%s: no feed file (nothing to import)' % path, []
    with WriterLock(db_root), open(path, 'rb') as f:
        w = DayWriter(day_dir(db_root, day), day, database, node)
        try:
            r = import_jsonl(w, f, os.path.basename(path))
        finally:
            w.close()
    return ('%s: %d lines, %d objects added, %d already in the day, %d errors' % (
        path, r['lines'], r['objects'], r['skipped'], len(r['errors']))), r['errors']
