# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
import datetime
import json
import os
import tempfile
import unittest

from oca_common import clock
from oca_managers import manager as M

D = datetime.date(2026, 11, 18)


def et(h, m, s=0, day=D):
    return datetime.datetime(day.year, day.month, day.day, h, m, s, tzinfo=clock.ET)


class FakeProc:
    def __init__(self):
        self.rc, self.pid = None, None

    def poll(self):
        return self.rc

    def send_signal(self, s):
        self.rc = -2

    def wait(self, timeout=None):
        return self.rc


class Base(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        os.environ['OCA_DATA'] = self.tmp.name
        for v in ('OCAvar', 'OCAetc', 'OCAlogs', 'OCAscreeners'):
            os.environ.pop(v, None)
        self.runs = []
        self.t = et(10, 0, 0)

    def tearDown(self):
        self.tmp.cleanup()

    def runner(self, job):
        p = FakeProc()
        self.runs.append((job, p))
        return p

    def finish(self, rc=0):
        self.runs[-1][1].rc = rc

    def history(self, m):
        return [json.loads(x) for x in open(m.files.history).read().splitlines()] if os.path.exists(
            m.files.history) else []


class CipManagerTest(Base):
    def test_cadence_chain_and_daily(self):
        m = M.Manager('oca_cip_manager', runner=self.runner, now=lambda: self.t)
        m.cfg['follow_every_min'] = 0                            # (market_follow has its own test)
        m.step()
        self.assertEqual([j for j, _ in self.runs], ['cip'])
        for expect in ('cip_feed', 'cone_forecast'):
            self.finish()
            m.step()
            self.assertEqual(self.runs[-1][0], expect)
        self.finish()
        m.step()
        self.assertEqual(len(self.runs), 3)                      # nothing until 10:15
        self.t = et(10, 15, 2)
        m.step()
        self.assertEqual(self.runs[-1][0], 'cip')
        h = self.history(m)
        self.assertEqual([r['job'] for r in h], ['cip', 'cip_feed', 'cone_forecast'])
        self.assertEqual(h[0]['why'], 'schedule')
        st = json.load(open(m.files.state))
        self.assertEqual(st['child']['job'], 'cip')
        self.assertTrue(st['next'])

    def test_failed_job_ends_the_chain_and_daily_jobs(self):
        self.t = et(0, 40, 1)
        m = M.Manager('oca_cip_manager', runner=self.runner, now=lambda: self.t)
        m.cfg['follow_every_min'] = 0
        m.step()
        self.assertEqual(self.runs[-1][0], 'validate')           # 00:40 (the :30 CIP slot is past its 5 min)
        self.finish(1)
        m.step()
        self.assertEqual(len(self.runs), 1)                      # cone_score not run after a failed validate

    def test_catchup_window(self):
        self.t = et(10, 4, 0)
        m = M.Manager('oca_cip_manager', runner=self.runner, now=lambda: self.t)
        m.cfg['follow_every_min'] = 0
        m.cfg['tasks'] = []
        m.step()
        self.assertEqual(self.history(m), [])
        self.assertEqual(self.runs[-1][0], 'cip')               # 4 min late: caught up
        self.finish()
        m2 = M.Manager('oca_cip_manager', runner=self.runner, now=lambda: et(10, 6, 0))
        m2.cfg['follow_every_min'] = 0
        m2.cfg['tasks'] = []
        n = len(self.runs)
        m2.step()
        self.assertEqual(len(self.runs), n)                      # 6 min late: skipped


    def test_shorts_scan_after_the_cip_chain_when_enabled(self):
        cfg = dict(M.DEFAULTS['oca_cip_manager'], shorts_enabled=True)
        slots = M.Schedule('oca_cip_manager', cfg).day_slots(D)
        self.assertEqual(next(j for _, j, tag in slots if tag == 'cip'), ['cip', 'cip_feed', 'cone_forecast',
                                                                         'shorts_scan'])
        slots = M.Schedule('oca_cip_manager', M.DEFAULTS['oca_cip_manager']).day_slots(D)
        self.assertNotIn('shorts_scan', next(j for _, j, tag in slots if tag == 'cip'))

    def test_site_export_every_15_min_and_after_the_flatten(self):
        slots = M.Schedule('oca_cip_manager', M.DEFAULTS['oca_cip_manager']).day_slots(D)
        at = [t.strftime('%H:%M') for t, jobs, tag in slots if jobs == ['site_export']]
        self.assertEqual((len(at), at[:4], at[-2:]), (97, ['00:05', '00:20', '00:35', '00:50'], ['23:50', '23:58']))

    def test_market_follow_every_5_min(self):
        self.t = et(10, 2, 0)
        m = M.Manager('oca_cip_manager', runner=self.runner, now=lambda: self.t)
        m.cfg['tasks'] = []
        m.step()
        self.assertEqual([j for j, _ in self.runs], ['market_follow'])
        self.finish()
        self.t = et(10, 7, 1)
        m.step()
        self.assertEqual(self.runs[-1][0], 'market_follow')
        follow = [t.strftime('%H:%M') for t, _, tag in M.Schedule('oca_cip_manager', m.cfg).day_slots(D)
                  if tag == 'market_follow']
        self.assertEqual((len(follow), follow[:3]), (288, ['00:02', '00:07', '00:12']))


class TraderManagerTest(Base):
    def test_cycles_only_with_todays_plan_and_flatten(self):
        plan = {'day': '2026-11-17'}
        m = M.Manager('oca_trader_manager/coinbase/virtual', runner=self.runner, now=lambda: self.t,
                      plan_day=lambda: plan['day'])
        m.step()
        self.assertEqual(self.runs, [])                          # yesterday's plan: no cycles
        plan['day'] = '2026-11-18'
        self.t = et(10, 1, 0)
        m.step()
        self.assertEqual([j for j, _ in self.runs], ['trader_cycle'])
        self.t = et(10, 2, 0)                                    # still running: the 10:02 cycle is dropped
        m.step()
        self.assertEqual(len(self.runs), 1)
        self.finish()
        self.t = et(10, 3, 0)
        m.step()
        self.assertEqual(len(self.runs), 2)
        self.finish()
        self.t = et(23, 55, 0)
        m.step()
        self.assertEqual(self.runs[-1][0], 'flatten')
        self.finish()
        self.t = et(23, 57, 0)
        m.step()
        self.assertEqual(self.runs[-1][0], 'flatten')            # no cycles after the flatten

    def test_fall_back_night_second_hour(self):
        fb = datetime.date(2026, 11, 1)
        m = M.Manager('oca_trader_manager/coinbase/virtual', runner=self.runner,
                      now=lambda: self.t, plan_day=lambda: '2026-11-01')
        first = datetime.datetime(2026, 11, 1, 1, 30, tzinfo=clock.ET)               # 01:30 EDT
        second = datetime.datetime(2026, 11, 1, 1, 30, fold=1, tzinfo=clock.ET)      # 01:30 EST, an hour later
        self.t = first
        m.step()
        self.assertEqual(len(self.runs), 1)
        self.finish()
        self.t = second
        m.step()
        self.assertEqual(len(self.runs), 2)                      # the repeated hour has its own cycles

    def test_restart_does_not_rerun_a_slot(self):
        m = M.Manager('oca_trader_manager/coinbase/virtual', runner=self.runner, now=lambda: self.t,
                      plan_day=lambda: '2026-11-18')
        m.step()
        self.finish()
        m.step()
        m2 = M.Manager('oca_trader_manager/coinbase/virtual', runner=self.runner, now=lambda: self.t,
                       plan_day=lambda: '2026-11-18')
        m2.step()
        self.assertEqual(len(self.runs), 1)

    def test_shorts_on_the_same_beat(self):
        os.makedirs(os.path.join(self.tmp.name, 'etc'))
        with open(os.path.join(self.tmp.name, 'etc', 'oca_trader_manager.json'), 'w') as f:
            json.dump({'shorts_enabled': True}, f)
        m = M.Manager('oca_trader_manager/coinbase/virtual', runner=self.runner, now=lambda: self.t,
                      plan_day=lambda: '2026-11-18')
        m.step()
        self.finish()
        m.step()
        self.assertEqual([j for j, _ in self.runs], ['trader_cycle', 'shorts_cycle'])

    def test_paper_and_live_refused(self):
        os.makedirs(os.path.join(self.tmp.name, 'etc'))
        with open(os.path.join(self.tmp.name, 'etc', 'oca_trader_manager.json'), 'w') as f:
            json.dump({'mode': 'paper'}, f)
        with self.assertRaises(SystemExit):
            M.Manager('oca_trader_manager/coinbase/virtual', runner=self.runner, now=lambda: self.t)
        self.assertEqual(M.main(['oca_trader_manager', '--mode', 'live', 'status']), 64)


class HoldAndNewsTest(Base):
    def test_slots(self):
        tam = M.Schedule('oca_hold_manager/tam', M.DEFAULTS['oca_hold_manager/tam']).day_slots(D)
        fam = M.Schedule('oca_hold_manager/fam', M.DEFAULTS['oca_hold_manager/fam']).day_slots(D)
        self.assertEqual((len(tam), tam[0][0].minute, tam[0][1]), (24, 10, ['tam', 'tam_cone_forecast']))
        self.assertEqual([t.strftime('%H:%M') for t, _, _ in fam], ['00:20', '04:20', '08:20', '12:20', '16:20',
                                                                     '20:20'])
        news = M.Schedule('oca_news_manager', M.DEFAULTS['oca_news_manager']).day_slots(D)
        self.assertEqual(len(news), 192 + 288)                  # news + check every 15 min, breaking every 5 (11/24)
        fb = M.Schedule('oca_cip_manager', M.DEFAULTS['oca_cip_manager']).day_slots(datetime.date(2026, 11, 1))
        cip = [t for t, _, tag in fb if tag == 'cip']
        self.assertEqual(len(cip), 96)                           # wall-clock slots: 01:00-01:45 once
        self.assertEqual(len(set(cip)), 96)
        self.assertEqual([t.strftime('%H:%M') for t in cip][4:9], ['01:00', '01:15', '01:30', '01:45', '02:00'])
        ff = M.Schedule('oca_hold_manager/tam', M.DEFAULTS['oca_hold_manager/tam']).day_slots(datetime.date(2026, 3, 8))
        self.assertEqual(len(ff), 24)                            # 02:10 does not exist: it runs at 03:10 too

    def test_controls_pause_run_reload(self):
        self.t = et(10, 10, 0)
        m = M.Manager('oca_hold_manager/tam', runner=self.runner, now=lambda: self.t)
        M.send('oca_hold_manager/tam', 'pause')
        m.step()
        self.assertEqual(self.runs, [])
        self.assertTrue(self.history(m)[-1]['skipped'].startswith('paused'))
        M.send('oca_hold_manager/tam', 'resume')
        M.send('oca_hold_manager/tam', 'run', job='tam')
        m.step()
        self.assertEqual([j for j, _ in self.runs], ['tam'])
        self.finish()
        m.step()
        self.assertEqual(self.history(m)[-1]['why'], 'by hand')
        os.makedirs(os.path.join(self.tmp.name, 'etc', 'oca_hold_manager'))
        with open(os.path.join(self.tmp.name, 'etc', 'oca_hold_manager', 'tam.json'), 'w') as f:
            json.dump({'every_min': 30}, f)
        m.step()
        self.assertEqual(m.cfg['every_min'], 30)                 # hot reload on mtime



class PlReportTest(Base):
    def test_pl_report_at_2359(self):     # 12/21: the daily P/L report (oca_prod manager.h's twin)
        slots = M.Schedule('oca_cip_manager', M.DEFAULTS['oca_cip_manager']).day_slots(D)
        self.assertEqual([t.strftime('%H:%M') for t, jobs, tag in slots if jobs == ['pl_report']], ['23:59'])
        self.assertIn('pl_report', M.JOBS)


class SelfUpdateTest(Base):
    """12/23 (owner: "add, change, or remove a core without a restart"): the manager starts itself again into new code
    at a quiet moment (oca_prod self_update_test.cpp's twin)."""

    def manager(self, updated=True):
        self.t = et(10, 3, 0)
        m = M.Manager('oca_hold_manager/tam', runner=self.runner, now=lambda: self.t)
        self.execs = []
        m.program_updated = lambda: updated
        m.reexec = lambda: self.execs.append(time_now())
        return m

    def test_quiet_moment_only(self):
        m = self.manager()
        m.child = {'job': 'tam'}
        m.self_update(100.0)
        self.assertEqual(self.execs, [])                    # a job runs: later
        m.child, m.queue = None, [('tam_cone_forecast', 0, 'x')]
        m.self_update(110.0)
        self.assertEqual(self.execs, [])                    # a chain is queued: later
        m.queue = []
        m.self_update(120.0)
        self.assertEqual(len(self.execs), 1)
        self.assertIsNone(m.program_updated)                # the exec "failed" (the fake returns): no retry loop
        m.self_update(130.0)
        self.assertEqual(len(self.execs), 1)

    def test_every_10_seconds_and_switch(self):
        calls = []
        m = self.manager()
        m.program_updated = lambda: calls.append(1) or False
        for t in (100.0, 101.0, 109.9, 110.0):
            m.self_update(t)
        self.assertEqual(len(calls), 2)
        m.program_updated = lambda: True
        m.cfg['reload_on_update'] = False
        m.self_update(200.0)
        self.assertEqual(self.execs, [])

    def test_code_watch_needs_two_same_checks(self):
        f = os.path.join(self.tmp.name, 'code.py')
        open(f, 'w').write('a = 1\n')
        w = M.code_watch([f])
        self.assertFalse(w())
        open(f, 'w').write('a = 22\n')
        os.utime(f, ns=(1, 10 ** 18))
        self.assertFalse(w())                               # new: seen once
        self.assertTrue(w())                                # the same twice: start into it

    def test_exec_into_new_code(self):
        """A real loop process: its manager.py replaced, it execs into the new file with the same pid."""
        import shutil
        import subprocess
        import sys
        import time
        src = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
        py = os.path.join(self.tmp.name, 'py')
        for pkg in ('oca_managers', 'oca_common'):
            shutil.copytree(os.path.join(src, pkg), os.path.join(py, pkg),
                            ignore=shutil.ignore_patterns('tests', '__pycache__'))
        # paused (no job starts in the test) through OCA_MGR_PAUSED, the way a pause carries over an exec
        env = dict(os.environ, PYTHONPATH=py, OCA_DATA=self.tmp.name, PYTHONDONTWRITEBYTECODE='1', OCA_MGR_PAUSED='test')
        p = subprocess.Popen([sys.executable, '-m', 'oca_managers.manager', 'oca_news_manager', 'loop'], env=env, cwd=py,
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        log = os.path.join(self.tmp.name, 'logs', 'oca_news_manager.log')
        try:
            t0 = time.time()
            while time.time() - t0 < 20 and 'started (pid' not in (open(log).read() if os.path.exists(log) else ''):
                time.sleep(0.2)
            mf = os.path.join(py, 'oca_managers', 'manager.py')
            new = mf + '.new'
            shutil.copy(mf, new)
            open(new, 'a').write('\n# a new build\n')
            os.replace(new, mf)                              # the way an install renames a new file in
            t0 = time.time()
            while time.time() - t0 < 40 and 'started again into new code' not in open(log).read():
                time.sleep(0.5)
            text = open(log).read()
            self.assertIn('the code was updated', text)
            self.assertIn('started again into new code (pid %d' % p.pid, text)
            self.assertIsNone(p.poll())
            t0 = time.time()
            while time.time() - t0 < 10:
                st = json.load(open(os.path.join(self.tmp.name, 'var', 'oca_news_manager', 'state.json')))
                if st.get('started', 0) > 0 and 'again' in open(log).read() and st.get('pid') == p.pid:
                    break
                time.sleep(0.5)
            self.assertEqual((st['pid'], st['paused'], st['reason']), (p.pid, True, 'test'))   # the pause carried over
        finally:
            p.terminate()
            p.wait(timeout=30)


def time_now():
    import time
    return time.time()


class EnsureTest(Base):
    def test_ensure_leaves_a_stopped_manager_stopped(self):
        started = []
        real = M.start
        M.start = lambda name, core, foreground=False: started.append(name) or 0
        try:
            self.assertEqual(M.stop('oca_news_manager'), 0)          # not running: still marked stopped
            files = M.Files('oca_news_manager')
            self.assertTrue(os.path.exists(os.path.join(files.root, 'stopped')))
            self.assertEqual(M.ensure('oca_news_manager', 'dev'), 0)
            self.assertEqual(started, [])                             # a planned stop is not undone by cron
            os.unlink(os.path.join(files.root, 'stopped'))
            M.ensure('oca_news_manager', 'dev')
            self.assertEqual(started, ['oca_news_manager'])
        finally:
            M.start = real

    def test_start_clears_the_mark(self):
        files = M.Files('oca_cip_manager')
        open(os.path.join(files.root, 'stopped'), 'w').close()
        real_fork = os.fork
        os.fork = lambda: 1                                          # the parent side only: nothing is started
        try:
            M.start('oca_cip_manager', 'dev')
        finally:
            os.fork = real_fork
        self.assertFalse(os.path.exists(os.path.join(files.root, 'stopped')))


if __name__ == '__main__':
    unittest.main()
