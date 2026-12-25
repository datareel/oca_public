#!/usr/bin/env python3
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""test_oca_repl_hub.py - oca_repl_hub (cpp/oca_ops/oca_repl_hub.cpp): OCA's replication, one gxObjRepl node per host.

  python3 cpp/oca_ops/test_oca_repl_hub.py      (cpp/bin/oca_repl_hub built from this tree)

Real days are COPIED (read only) from $OCA_REPL_SOURCE (default ~/oca_data) into a scratch folder; nothing is written
outside it. Certificates: a throwaway CA made here with openssl. Checks: nothing is sent for a database not in
flags/replicate; every listed database's days reach the copy and export byte for byte the same; a second pass sends
nothing new; a day whose store was made again (a new commit.bin) goes again and the copy, seeing the same text, keeps
its day (the primary sends only a changed text); a restarted copy keeps its applied state (no import again).

test_reconnect (11/28/2026): the primary runs (not --once) through a TCP relay that stands in for the DRLB tunnel.
The relay is cut while the two are in sync (the primary is left with a dead socket, as on 11/21 and 11/28) and
started again: the primary must reconnect by itself on its heartbeat, with no new put; a day added while the relay is
down must reach the copy once it is back (retries with backoff, logged).
test_conf_change (12/23/2026, no restart): the primary starts on an objrepl.conf naming a dead port; a broken conf is
logged and ignored; the fixed conf is picked up by the running primary (same pid), and every day reaches the copy.
"""
import socket
import sys
import threading
import os
import shutil
import subprocess
import tempfile
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
BIN = HERE.parents[0] / 'bin' / 'oca_repl_hub'
DBTOOL = HERE.parents[0] / 'bin' / 'oca_db'
SRC = Path(os.environ.get('OCA_REPL_SOURCE', os.path.expanduser('~/oca_data'))) / 'db'
PORT = int(os.environ.get('OCA_REPL_TEST_PORT', '27491'))
RELAY_PORT = PORT + 1


class Relay:
    """127.0.0.1:LISTEN -> 127.0.0.1:TARGET, byte for byte; stop() closes the listener and every connection."""

    def __init__(self, listen, target):
        self.listen, self.target, self.conns, self.accepted = listen, target, [], 0
        self.srv = socket.socket()
        self.srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        self.srv.bind(('127.0.0.1', listen))
        self.srv.listen(8)
        self.stopped = False
        threading.Thread(target=self._accept, daemon=True).start()

    def _pipe(self, a, b):
        try:
            while True:
                d = a.recv(65536)
                if not d:
                    break
                b.sendall(d)
        except OSError:
            pass
        for s in (a, b):
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    def _accept(self):
        while not self.stopped:
            try:
                c, _ = self.srv.accept()
            except OSError:
                return
            try:
                u = socket.create_connection(('127.0.0.1', self.target), timeout=5)
                u.settimeout(None)
            except OSError:
                c.close()
                continue
            self.accepted += 1
            self.conns += [c, u]
            threading.Thread(target=self._pipe, args=(c, u), daemon=True).start()
            threading.Thread(target=self._pipe, args=(u, c), daemon=True).start()

    def stop(self):
        self.stopped = True
        try:
            self.srv.shutdown(socket.SHUT_RDWR)    # wakes the accept() (a close alone leaves the listener up)
        except OSError:
            pass
        self.srv.close()
        for s in self.conns:
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            s.close()
        self.conns = []
DBS = ['cip', 'forecast', 'journal', 'learn', 'market', 'news', 'news_learn', 'realtime', 'settings']


def run(*a, **kw):
    return subprocess.run([str(x) for x in a], capture_output=True, text=True, timeout=kw.pop('timeout', 120), **kw)


def make_pki(d):
    d.mkdir(parents=True)
    run('openssl', 'req', '-x509', '-newkey', 'rsa:2048', '-nodes', '-keyout', d / 'ca.key', '-out', d / 'ca.pem',
        '-days', '2', '-subj', '/CN=test-ca')
    for n, cn in (('primary', 'objrepl-primary'), ('copy', 'objrepl-copy')):
        run('openssl', 'req', '-newkey', 'rsa:2048', '-nodes', '-keyout', d / f'{n}.key', '-out', d / f'{n}.csr',
            '-subj', f'/CN={cn}')
        (d / f'{n}.ext').write_text('subjectAltName=DNS:localhost,IP:127.0.0.1\nextendedKeyUsage=serverAuth,clientAuth\n')
        run('openssl', 'x509', '-req', '-in', d / f'{n}.csr', '-CA', d / 'ca.pem', '-CAkey', d / 'ca.key',
            '-CAcreateserial', '-out', d / f'{n}.pem', '-days', '2', '-extfile', d / f'{n}.ext')


class OcaReplHubTest(unittest.TestCase):
    def setUp(self):
        if not BIN.exists():
            self.fail(f'{BIN} is not built (cmake --build cpp/build --target oca_repl_hub)')
        self.tmp = Path(tempfile.mkdtemp())
        self.data = self.tmp / 'data'
        self.procs = []
        self.days = {}
        for db in DBS:
            src = SRC / db / 'oodb'
            days = sorted(str(p.relative_to(src)) for p in src.glob('????/??/??') if (p / 'commit.bin').exists())
            if not days:
                continue
            day = days[-1]
            dst = self.data / 'db' / db / 'oodb' / day
            dst.parent.mkdir(parents=True)
            shutil.copytree(src / day, dst, ignore=shutil.ignore_patterns('*.lock'))
            self.days[db] = day.replace('/', '-')
        if len(self.days) < 3:
            self.fail(f'{SRC} has fewer than 3 OCA databases with days (set OCA_REPL_SOURCE)')
        pki = self.tmp / 'pki'
        make_pki(pki)
        hub = self.data / 'db' / 'objrepl' / 'hub'
        hub.mkdir(parents=True)
        (hub / 'objrepl.conf').write_text(f'name oca-hub\ncopy 127.0.0.1:{PORT}\nca {pki}/ca.pem\n'
                                          f'cert {pki}/primary.pem\nkey {pki}/primary.key\n')
        self.conf = self.tmp / 'copy.conf'
        self.conf.write_text(f'name oca-hub-standby\npeer-name oca-hub\nlisten 127.0.0.1:{PORT}\n'
                             f'allow-cn objrepl-primary\nca {pki}/ca.pem\ncert {pki}/copy.pem\nkey {pki}/copy.key\n')
        self.into = self.tmp / 'into'
        (self.data / 'flags').mkdir(parents=True)

    def tearDown(self):
        for r in getattr(self, 'relays', []):
            r.stop()
        for p in self.procs:
            if p.poll() is None:
                p.terminate()
                p.wait(30)
        shutil.rmtree(self.tmp)

    def start_copy(self):
        p = subprocess.Popen([str(BIN), 'copy', '--root', str(self.tmp / 'copyroot'), '--conf', str(self.conf),
                              '--into', str(self.into)], stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        self.procs.append(p)
        time.sleep(1.5)
        return p

    def primary_once(self):
        r = run(BIN, 'primary', '--data', self.data, '--once', timeout=120)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r

    def status(self, path):
        out = {}
        try:
            for line in Path(path).read_text().splitlines():
                k, _, v = line.partition(' ')
                out[k] = v
        except OSError:
            pass
        return out

    def wait_imports(self, n, secs=60):
        for _ in range(secs * 5):
            if int(self.status(self.into / 'oca_repl_hub.status').get('imports', '0')) >= n:
                return
            time.sleep(0.2)
        self.fail(f'the copy never imported {n} days: {self.status(self.into / "oca_repl_hub.status")}')

    def export(self, db, day, side):
        a = ['--data', self.data] if side == 'primary' else ['--into', self.into]
        r = run(BIN, 'export', db, day, *a)
        self.assertEqual(r.returncode, 0, r.stderr)
        return r.stdout

    def test_repl(self):
        listed = sorted(self.days)
        # not listed: nothing goes
        (self.data / 'flags' / 'replicate').write_text('# test\n')
        self.start_copy()
        self.primary_once()
        self.assertEqual(self.status(self.data / 'db' / 'objrepl' / 'hub' / 'oca_repl_hub.status').get('puts'), '0')
        # listed: every day goes and exports the same on the copy
        (self.data / 'flags' / 'replicate').write_text(''.join(f'db/{d}\n' for d in listed))
        self.primary_once()
        self.wait_imports(len(listed))
        for db in listed:
            self.assertEqual(self.export(db, self.days[db], 'primary'), self.export(db, self.days[db], 'copy'), db)
        # nothing changed: nothing more goes
        r = self.primary_once()
        self.assertIn('puts 0', (self.data / 'db' / 'objrepl' / 'hub' / 'oca_repl_hub.status').read_text())
        # a day made again from its own export (a new store): sent again, the same text on the copy
        db, day = listed[0], self.days[listed[0]]
        text = self.export(db, day, 'primary')
        lines = text.splitlines(keepends=True)
        body = [l for l in lines if not l.startswith('#')]
        if DBTOOL.exists() and len(body) > 2 and db != 'market':
            exp = self.tmp / 'changed.txt'
            exp.write_text(text)
            folder = self.data / 'db' / db / 'oodb' / day.replace('-', '/')
            shutil.rmtree(folder)
            r = run(DBTOOL, '--database', db, '--root', self.data / 'db' / db, '--import', exp)
            self.assertEqual(r.returncode, 0, r.stderr + r.stdout)
            self.primary_once()                    # a new store with the same text: nothing goes
            st = self.status(self.data / 'db' / 'objrepl' / 'hub' / 'oca_repl_hub.status')
            self.assertEqual(st.get('puts'), '0', st)
            time.sleep(3)                          # the same text: the copy keeps its day (no import again)
            self.assertEqual(self.status(self.into / 'oca_repl_hub.status').get('imports'), str(len(listed)))
            self.assertEqual(self.export(db, day, 'primary'), self.export(db, day, 'copy'))
        # a restarted copy keeps its applied state
        for p in self.procs:
            p.terminate()
            p.wait(30)
        before = self.status(self.into / 'oca_repl_hub.status').get('imports')
        self.start_copy()
        time.sleep(3)
        self.assertEqual(self.status(self.into / 'oca_repl_hub.status').get('imports'), '0',
                         'a restarted copy imports nothing again (its counter starts at 0)')
        self.assertTrue(before)

    def wait_for(self, what, cond, secs):
        for _ in range(secs * 5):
            v = cond()
            if v:
                return v
            time.sleep(0.2)
        log = self.tmp / 'primary.log'
        extra = log.read_text() if log.exists() else ''
        self.fail(f'{what} not seen in {secs} s: {self.status(self.data / "db" / "objrepl" / "hub" / "oca_repl_hub.status")}\n{extra}')

    def test_reconnect(self):
        listed = sorted(self.days)
        hub = self.data / 'db' / 'objrepl' / 'hub'
        conf = hub / 'objrepl.conf'
        conf.write_text(conf.read_text().replace(f'copy 127.0.0.1:{PORT}', f'copy 127.0.0.1:{RELAY_PORT}'))
        first = listed[:-1]
        (self.data / 'flags' / 'replicate').write_text(''.join(f'db/{d}\n' for d in first))
        self.relays = [Relay(RELAY_PORT, PORT)]
        self.start_copy()
        log = self.tmp / 'primary.log'
        lf = open(log, 'w')
        p = subprocess.Popen([str(BIN), 'primary', '--data', str(self.data), '--heartbeat', '5', '--retry-max', '10'],
                             stdout=subprocess.DEVNULL, stderr=lf)
        self.procs.append(p)
        self.wait_imports(len(first))
        hs = lambda: self.status(hub / 'oca_repl_hub.status')
        self.wait_for('link up', lambda: hs().get('link') == 'up', 30)
        # the tunnel drops while in sync: no put follows, the primary must notice and reconnect by itself
        relay = self.relays[0]
        n0 = relay.accepted
        relay.stop()
        self.wait_for('link down', lambda: hs().get('link') == 'down', 60)
        self.relays.append(Relay(RELAY_PORT, PORT))
        self.wait_for('reconnect', lambda: hs().get('link') == 'up' and int(hs().get('reconnects', '0')) >= 1, 60)
        self.assertGreaterEqual(self.relays[-1].accepted, 1, 'the primary connected through the new relay')
        self.assertEqual(hs().get('puts'), str(len(first)), 'no new put was needed to reconnect')
        # the link idle past the heartbeat several times: it stays up (the heartbeat reuses it)
        time.sleep(12)
        self.assertEqual(hs().get('link'), 'up', hs())
        # down again, and a day is added while it is down: retried with backoff, sent once the relay is back
        self.relays[-1].stop()
        self.wait_for('link down', lambda: hs().get('link') == 'down', 60)
        (self.data / 'flags' / 'replicate').write_text(''.join(f'db/{d}\n' for d in listed))
        self.wait_for('a put while down', lambda: hs().get('puts') == str(len(listed)), 30)
        self.wait_for('several failed tries', lambda: int(hs().get('fail_streak', '0')) >= 3, 60)
        self.assertLess(int(self.status(self.into / 'oca_repl_hub.status').get('imports', '0')), len(listed))
        self.relays.append(Relay(RELAY_PORT, PORT))
        self.wait_imports(len(listed), secs=60)
        self.wait_for('link up', lambda: hs().get('link') == 'up', 30)
        st = hs()
        self.assertEqual(st.get('last_seq'), st.get('copy_applied'), st)
        db = listed[-1]
        self.assertEqual(self.export(db, self.days[db], 'primary'), self.export(db, self.days[db], 'copy'), db)
        p.terminate()
        p.wait(60)
        lf.close()
        text = log.read_text()
        self.assertIn('not reached', text)
        self.assertIn('reached again', text)
        print('\n' + text, file=sys.stderr)


    def test_conf_change(self):
        listed = sorted(self.days)
        hub = self.data / 'db' / 'objrepl' / 'hub'
        conf = hub / 'objrepl.conf'
        good = conf.read_text()
        conf.write_text(good.replace(f'copy 127.0.0.1:{PORT}', f'copy 127.0.0.1:{PORT + 7}'))
        (self.data / 'flags' / 'replicate').write_text(''.join(f'db/{d}\n' for d in listed))
        self.start_copy()
        log = self.tmp / 'primary.log'
        lf = open(log, 'w')
        p = subprocess.Popen([str(BIN), 'primary', '--data', str(self.data), '--heartbeat', '5', '--retry-max', '10'],
                             stdout=subprocess.DEVNULL, stderr=lf)
        self.procs.append(p)
        hs = lambda: self.status(hub / 'oca_repl_hub.status')
        self.wait_for('a failed try on the dead port', lambda: int(hs().get('fail_streak', '0')) >= 1, 60)
        conf.write_text('this is not a conf\n')
        time.sleep(7)
        self.assertIsNone(p.poll(), 'a bad conf does not stop the primary')
        conf.write_text(good)
        self.wait_imports(len(listed), secs=90)
        self.wait_for('link up', lambda: hs().get('link') == 'up', 30)
        self.assertEqual(hs().get('pid'), str(p.pid), 'the same process (no restart)')
        p.terminate()
        p.wait(60)
        lf.close()
        text = log.read_text()
        self.assertIn('does not load', text)
        self.assertIn('opening the node again', text)


if __name__ == '__main__':
    unittest.main()
