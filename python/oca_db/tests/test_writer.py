# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""writer.py with the datareel module (DataReel 7.5 beta 2+): a day made from JSONL rows, read back by reader.py, its
export imported again into a second day (the same export), a feed run again (every row skipped), a head behind its
data (a day from a writer before 7.5b3.post1: repaired at the next open), an older format refused, one writer at a time.
oca_prod's automate/tests/db_writer_parity.py checks these days with the C++ tools and PROD's own days."""

import datetime
import json
import os
import struct
import tempfile
import unittest
from pathlib import Path

from oca_db import jsonl, reader, spec, writer

DAY = '2026-11-19'
WHEN = datetime.datetime(2026, 11, 19, 15, 0, tzinfo=datetime.timezone.utc)


def rows():
    out = [jsonl.make('SettingsDay', 'settings:%s' % DAY, time=WHEN, node='dev', day=DAY)]
    for i, f in enumerate(['trade_settings.json', 'cip_settings.json']):
        sid = 'settings:%s:snap:%d' % (DAY, i)
        out.append(jsonl.make('SettingsSnapshot', sid, parent='settings:%s' % DAY, time=WHEN, node='dev', file=f,
                              sha1='ab%d' % i, text='{"a": %d}\n' % i, snap_time='10:00'))
        out.append(jsonl.make('SettingsChange', sid + ':a', parent=sid, time=WHEN, node='dev', file=f, key='a',
                              old=str(i), new=str(i + 1), narrative='a went up "one"\tstep' if i else ''))
    return [json.dumps(r, allow_nan=True) for r in out]


class WriterTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.db = self.root / 'db' / 'settings'

    def tearDown(self):
        self.tmp.cleanup()

    def feed(self, lines, name='f.jsonl'):
        p = self.root / name
        p.write_text(''.join(x + '\n' for x in lines))
        return writer.import_feed_file(self.db, 'settings', DAY, str(p), 'dev')

    def test_feed_read_export_import(self):
        line, errors = self.feed(rows())
        self.assertEqual(errors, [])
        self.assertIn('5 objects added', line)
        day = reader.Day(self.root, 'settings', DAY)
        self.assertEqual([o['class'] for o in day.objects],
                         ['SettingsDay', 'SettingsSnapshot', 'SettingsChange', 'SettingsSnapshot', 'SettingsChange'])
        self.assertEqual(day.get('settings:%s:snap:1:a' % DAY)['narrative'], 'a went up "one"\tstep')
        self.assertTrue(day.get('settings:%s:snap:0:a' % DAY)['narrative'].startswith('SettingsChange: file '))
        self.assertEqual(day.get('settings:%s:snap:0' % DAY)['parent'], 'settings:%s' % DAY)
        self.assertEqual(day.commit['objects'], 5)
        text = day.export_text()
        ex = self.root / 'export.txt'
        ex.write_text(text)
        other = self.root / 'other' / 'db' / 'settings'
        self.assertIn('imported 5 objects', writer.import_export_file(other, ex))
        self.assertEqual(reader.Day(self.root / 'other', 'settings', DAY).export_text(), text)
        # the indexes: one class key per object, the products none, every event key finds its object
        w = writer.DayWriter(writer.day_dir(self.db, DAY), DAY, 'settings')
        self.assertEqual(w.ix[2].count(), 5)
        for o in day.objects:
            self.assertEqual(w.find(o['event_id']), o['_addr'])
        w.close()

    def test_feed_again_skips_and_appends(self):
        self.feed(rows()[:3])
        line, errors = self.feed(rows())
        self.assertEqual(errors, [])
        self.assertIn('2 objects added, 3 already in the day', line)
        self.assertEqual(len(reader.Day(self.root, 'settings', DAY).objects), 5)

    def test_bad_rows(self):
        bad = json.loads(rows()[1])
        bad['nonsense'] = 1
        _, errors = self.feed([rows()[0], json.dumps(bad), '{"class": "Nope"}', 'not json'])
        self.assertEqual(len(errors), 3)
        self.assertIn('not members of SettingsSnapshot: nonsense', errors[0])

    def test_crash_before_the_head(self):
        d = writer.day_dir(self.db, DAY)
        w = writer.DayWriter(d, DAY, 'settings')
        cls = spec.CLASSES['SettingsDay']
        o = writer.defaults(cls)
        o.update(event_id='settings:%s' % DAY, time_us=1, day=DAY)
        w.set_root(w.append(cls, o))
        w._write_head = lambda b: None                  # a head behind its data (the pre-post1 crash window)
        w.commit()
        w.jrnl.close()
        w.jrnl = None
        w.cmap.close()
        w.cmap = None
        os.close(w.fd)
        w.fd = None
        w = writer.DayWriter(d, DAY, 'settings')
        self.assertIn('1 objects, seq 1', w.repaired)
        self.assertEqual((w.objects, w.seq, w.root != 0), (1, 1, True))
        w.close()
        self.assertEqual(len(reader.Day(self.root, 'settings', DAY).objects), 1)

    def test_old_format_refused(self):
        self.feed(rows()[:1])
        gxd = writer.day_dir(self.db, DAY) / 'objects.gxd'
        with open(gxd, 'r+b') as f:
            f.seek(writer.HEAD_AT + 4)
            f.write(struct.pack('<I', 1))
        with self.assertRaises(writer.WriteError) as e:
            writer.DayWriter(gxd.parent, DAY, 'settings')
        self.assertIn('format version 1', str(e.exception))

    def test_one_writer(self):
        with writer.WriterLock(self.db):
            with self.assertRaises(writer.WriteError):
                writer.WriterLock(self.db)

    def test_keys(self):
        k = writer._key(b'BTC-USD', -5, 7, 3)
        self.assertEqual(len(k), writer.KEY_BYTES)
        self.assertLess(writer._key(b'A', -1, 0), writer._key(b'A', 0, 0))   # time sorts as a signed number
        self.assertLess(writer._key(b'A', 5, 2), writer._key(b'A', 5, 10))


if __name__ == '__main__':
    unittest.main()
