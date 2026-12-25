# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA process managers (owner 11/18: the crons only run ensure jobs; OSA's design). Names, files and schedules are
shared with oca_prod's C++ managers (its proposal of 11/18, adopted):

  oca_cip_manager      market_follow every 5 min at :02 :07 ... (the download; only the primary_download repo);
                       a CIP run every cadence_min (15) on :00 :15 :30 :45 ET, then cip_feed and cone_forecast;
                       daily (ET): 00:40 validate then cone_score (yesterday, every model), 01:00 regression_fit,
                       cone_fit, tam_cone_fit, fam_cone_fit.
                       (00:05 market_import is oca_prod's C++ Market DB import: not a DEV job.) Sunday 02:20 patterns.
                       tasks [{every_min, offset_min, jobs}]: site_export (the ocacore.com file) at :05 :20 :35 :50,
                       and daily 23:58 after the flatten (12/04/2026).
  oca_trader_manager   unit <api>/<mode> (coinbase/virtual in DEV): a trader_cycle every cycle_sec (60) while the
                       day's plan file is for today, and a shorts_cycle on the same beat when shorts_enabled; 23:55:00
                       ET: flatten (trader, then shorts); no cycles from 23:55 until the new day's first plan.
                       DEV: the mode must be virtual (paper is the production core's, live is refused).
  oca_hold_manager     --model tam: every hour at :10; --model fam: every 4 hours at :20 (00:20, 04:20 ...); each run
                       then its cone (tam_cone_forecast / fam_cone_forecast)
  oca_news_manager     (DEV addition, proposed to oca_prod) news every 15 min at :05 :20 :35 :50, the process
                       check every 15 min at :08 :23 :38 :53

Slots run once per core; a slot missed by more than catchup_min (5) is skipped and logged. One child job at a time
per manager; a slot that comes while a child runs waits (within catchup_min) or is skipped.

Files (X = the manager name; the hold manager adds /<model>, the trader /<api>/<mode>):
  $OCA_DATA/var/X/        lock (flock, the manager pid), supervisor.lock, state.json, history.jsonl (last 2000),
                          control/<time>_<cmd>.json, heartbeat (mtime)
  $OCA_DATA/etc/X.json    config (defaults when missing, hot-reloaded on mtime); etc/oca_hold_manager/<model>.json
  $OCA_DATA/logs/X.log    the manager's log; each child's output goes to logs/X_<job>_<YYYYmmdd>.log
state.json: {pid, started, heartbeat, paused, reason, child: {job, slot, start, pid} | null,
             last_run: {job, slot, start, end, rc}, next: [{job, at}]} (Unix floats)
history.jsonl: {job, slot, start, end, rc, why} (why: schedule | by hand | catch-up), plus {job, slot, skipped}.
Commands: ensure, start [--foreground], stop [--wait S], status [--json], reload, run JOB, pause, resume (--core NAME);
exit 0 ok, 3 already running. A stop lets the running child finish first.
New code with no restart (owner 12/23/2026; oca_prod manager.h self_update's twin): when the manager's own Python files
(oca_managers/, oca_common/) change, the loop starts itself again into the new code at its first quiet moment (no job
running or queued), with the same pid (exec): the slots already run come back from history.jsonl, a pause carries over.
Checked every 10 s; the new files must look the same on two checks in a row. Config "reload_on_update": false keeps
the old code.
Standard library only.
"""

from __future__ import annotations

import argparse
import datetime
import json
import os
import signal
import subprocess
import sys
import time

try:
    import fcntl
except ImportError:   # pragma: no cover
    fcntl = None

from oca_common import clock

HANG_SEC = 180
HISTORY_KEEP = 2000
LOOP_SEC = 1.0
JOBS = ('market_follow', 'cip', 'cip_feed', 'shorts_scan', 'cone_forecast', 'market_import', 'validate', 'cone_score', 'regression_fit', 'cone_fit',
        'trader_cycle', 'shorts_cycle', 'winter_cycle', 'flatten', 'tam', 'fam', 'news', 'check', 'patterns', 'tam_cone_forecast',
        'fam_cone_forecast', 'tam_cone_fit', 'fam_cone_fit', 'db_import', 'breaking', 'scoreboard', 'site_export', 'event_wake', 'pl_report')   # db_import: oca_prod's daily job only

DEFAULTS = {
    'oca_cip_manager': {'cadence_min': 15, 'catchup_min': 5, 'timeout_sec': 1500,
                        'follow_every_min': 5, 'follow_offset_min': 2, 'shorts_enabled': False,
                        'daily': [{'at': '00:40', 'jobs': ['validate', 'cone_score']},
                                  {'at': '01:00', 'jobs': ['regression_fit', 'cone_fit', 'tam_cone_fit', 'fam_cone_fit']},
                                  {'at': '02:20', 'days': [6], 'jobs': ['patterns']},
                                  {'at': '23:58', 'jobs': ['site_export']},
                                  {'at': '23:59', 'jobs': ['pl_report']}],   # 12/21: the daily P/L report
                        # 12/04: the ocacore.com site export every 15 min after the CIP chain (:05 :20 :35 :50) and
                        # once after the 23:55 flatten (23:58)
                        'tasks': [{'every_min': 15, 'offset_min': 5, 'jobs': ['site_export']}]},
    'oca_trader_manager': {'api': 'coinbase', 'mode': 'virtual', 'cycle_sec': 60, 'catchup_min': 5,
                           'flatten_at': '23:55', 'shorts_enabled': False, 'timeout_sec': 240},
    'oca_hold_manager/tam': {'every_min': 60, 'offset_min': 10, 'catchup_min': 5, 'timeout_sec': 1800},
    'oca_hold_manager/fam': {'every_min': 240, 'offset_min': 20, 'catchup_min': 5, 'timeout_sec': 3600},
    'oca_news_manager': {'catchup_min': 5, 'timeout_sec': 600,
                         'tasks': [{'every_min': 15, 'offset_min': 5, 'jobs': ['news']},
                                   {'every_min': 15, 'offset_min': 8, 'jobs': ['check']},
                                   {'every_min': 5, 'offset_min': 2, 'jobs': ['breaking']}]},
}


def name_of(manager, model=None, api='coinbase', mode='virtual'):
    if manager == 'oca_hold_manager':
        return 'oca_hold_manager/%s' % model
    if manager == 'oca_trader_manager':
        return 'oca_trader_manager/%s/%s' % (api, mode)
    return manager


def _minutes(hhmm):
    h, m = (int(x) for x in hhmm.split(':'))
    return h * 60 + m


def _et_day_start(day):
    return datetime.datetime(day.year, day.month, day.day, tzinfo=clock.ET)


def _at(day, minute):
    """An ET wall-clock minute of a day as a real time: the first one on the fall-back night (01:30 happens twice:
    the slot runs once), and a minute the spring-forward night skips moves to the real time after it."""
    t = datetime.datetime(day.year, day.month, day.day, minute // 60, minute % 60, tzinfo=clock.ET)
    return t.astimezone(clock.UTC).astimezone(clock.ET)



def _slot_time(key, default):
    """The slot time of a done key '<tag>@<utc seconds>' (default when it has none)."""
    try:
        return float(key.rsplit('@', 1)[1])
    except (IndexError, ValueError):
        return default

class Schedule:
    """The slots of a manager: (slot time, [jobs], key) for one ET day."""

    def __init__(self, kind, cfg):
        self.kind, self.cfg = kind, cfg

    def day_slots(self, day, plan_ok=None):
        c, out = self.cfg, []
        if self.kind == 'oca_cip_manager':
            chain = ['cip', 'cip_feed', 'cone_forecast'] + (['shorts_scan'] if c.get('shorts_enabled') else [])
            for m in range(0, 1440, c['cadence_min']):
                out.append((_at(day, m), list(chain), 'cip'))
            if c.get('follow_every_min'):
                for m in range(c.get('follow_offset_min', 2) % c['follow_every_min'], 1440, c['follow_every_min']):
                    out.append((_at(day, m), ['market_follow'], 'market_follow'))
            for d in c.get('daily', []):
                if d.get('days') is None or day.weekday() in d['days']:
                    out.append((_at(day, _minutes(d['at'])), list(d['jobs']), d['jobs'][0]))
            for t in c.get('tasks', []):
                for m in range(t.get('offset_min', 0) % t['every_min'], 1440, t['every_min']):
                    out.append((_at(day, m), list(t['jobs']), t['jobs'][0]))
        elif self.kind.startswith('oca_hold_manager/'):
            model = self.kind.split('/')[1]
            for m in range(c['offset_min'] % c['every_min'], 1440, c['every_min']):
                out.append((_at(day, m), [model, '%s_cone_forecast' % model], model))
        elif self.kind == 'oca_news_manager':
            for t in c['tasks']:
                for m in range(t['offset_min'] % t['every_min'], 1440, t['every_min']):
                    out.append((_at(day, m), list(t['jobs']), t['jobs'][0]))
        elif self.kind.startswith('oca_trader_manager/'):
            flat = _minutes(c['flatten_at'])
            step = max(1, int(c['cycle_sec']))
            jobs = ['trader_cycle'] + (['shorts_cycle'] if c.get('shorts_enabled') else []) + \
                (['winter_cycle'] if c.get('winter_enabled') else [])     # the winter book (oca_winter, 12/08)
            start = _et_day_start(day).astimezone(clock.UTC)
            end = _at(day, flat).astimezone(clock.UTC)
            t = start
            while t < end:
                out.append((t.astimezone(clock.ET), jobs, 'cycle'))
                t += datetime.timedelta(seconds=step)
            out.append((_at(day, flat), ['flatten'], 'flatten'))
        return sorted(out, key=lambda x: x[0].timestamp())


class Files:
    def __init__(self, name, env=None):
        from oca_common import paths
        self.name = name
        self.root = os.path.join(paths.folder('var', env), name)
        self.control = os.path.join(self.root, 'control')
        os.makedirs(self.control, exist_ok=True)
        self.lock = os.path.join(self.root, 'lock')
        self.supervisor = os.path.join(self.root, 'supervisor.lock')
        self.heartbeat = os.path.join(self.root, 'heartbeat')
        self.state = os.path.join(self.root, 'state.json')
        self.history = os.path.join(self.root, 'history.jsonl')
        self.config = os.path.join(paths.folder('etc', env), name.split('/')[0] + '.json') \
            if not name.startswith('oca_hold_manager/') else os.path.join(paths.folder('etc', env),
                                                                           'oca_hold_manager', name.split('/')[1] + '.json')
        self.logs = paths.folder('logs', env)
        self.base = name.split('/')[0]


def _write_json(path, doc):
    tmp = path + '.tmp'
    with open(tmp, 'w') as f:
        json.dump(doc, f, indent=1, default=str)
    os.replace(tmp, path)


# The environment a job starts with (review 11/21 S1 / step 6): only these names, so a secret that reached the manager
# (a systemd user environment import, a login shell) never reaches a job. OCA_ENV_KEEP adds names (space separated).
# The same list as oca_prod's manager.h job_env_keeps.
JOB_ENV_KEEP = frozenset(('PATH', 'HOME', 'USER', 'LOGNAME', 'SHELL', 'LANG', 'TZ', 'CRON_TZ', 'TMPDIR', 'PWD', 'TERM',
                          'HOSTNAME', 'LD_LIBRARY_PATH', 'PYTHONPATH', 'DISPLAY', 'XAUTHORITY', 'WAYLAND_DISPLAY',
                          'XDG_RUNTIME_DIR', 'DBUS_SESSION_BUS_ADDRESS', 'SSH_AUTH_SOCK', 'OSA_UPLOAD_KEY', 'DRTRADE_GATE'))
JOB_ENV_PREFIXES = ('OCA', 'LC_', 'DRSECRETS_', 'EPDB_')


def job_env(env=None):
    """The job's environment: the allowed names of env (default os.environ) only."""
    env = os.environ if env is None else env
    extra = set((env.get('OCA_ENV_KEEP') or '').split())
    return {k: v for k, v in env.items() if k in JOB_ENV_KEEP or k in extra or k.startswith(JOB_ENV_PREFIXES)}


class Manager:
    def __init__(self, name, core='', env=None, runner=None, now=None, plan_day=None):
        self.name, self.core = name, core
        self.files = Files(name, env)
        self.runner = runner or self._spawn
        self.now = now or (lambda: clock.to_et())
        self.plan_day = plan_day or self._plan_day
        self.cfg_mtime = None
        self.cfg = self.load_config()
        self.child = None
        self.queue = []            # the rest of the current slot's job chain
        self.done = set()
        self.paused, self.reason, self.stopping = False, '', False
        self.started = time.time()
        self.last_run = None
        self.bus_init, self.bus_seen, self.bus_pending, self.bus_last = False, None, False, -1e18
        self.program_updated = None     # loop(): the code's own update check (none in tests); reexec returns on failure
        self.reexec = None
        self.update_tick = None
        self._trim_history()
        self._done_from_history()

    # ---- config ----

    def load_config(self):
        cfg = json.loads(json.dumps(DEFAULTS[self._kind()]))
        if os.path.exists(self.files.config):
            self.cfg_mtime = os.path.getmtime(self.files.config)
            cfg.update(json.load(open(self.files.config)))
        if self._kind().startswith('oca_trader_manager'):
            if cfg.get('mode') != 'virtual':
                raise SystemExit("oca_trader_manager: DEV runs mode virtual only (paper is the production core's, "
                                 "live is refused)")
        return cfg

    def _kind(self):
        return 'oca_trader_manager' if self.name.startswith('oca_trader_manager') else self.name

    def schedule(self):
        kind = self.name if not self.name.startswith('oca_trader_manager') else 'oca_trader_manager/x'
        return Schedule(kind, self.cfg)

    def _hot_reload(self):
        m = os.path.getmtime(self.files.config) if os.path.exists(self.files.config) else None
        if m != self.cfg_mtime:
            self.cfg = self.load_config()
            self.cfg_mtime = m
            self._log('config reloaded')

    # ---- io ----

    def _log(self, text):
        os.makedirs(self.files.logs, exist_ok=True)
        with open(os.path.join(self.files.logs, self.files.base + '.log'), 'a') as f:
            f.write('%s %s %s\n' % (clock.stamp(), self.name, text))

    def _history(self, rec):
        with open(self.files.history, 'a') as f:
            f.write(json.dumps(rec, default=str) + '\n')

    def _done_from_history(self):
        """A restart inside catchup_min never reruns a slot: the slots in history.jsonl (tag@slot) count as done
        (oca_prod's C++ manager does the same)."""
        if not os.path.exists(self.files.history):
            return
        for line in open(self.files.history).read().splitlines():
            try:
                r = json.loads(line)
            except ValueError:
                continue
            job, slot = r.get('job'), r.get('slot')
            if not job or not isinstance(slot, (int, float)):
                continue
            tag = 'cycle' if job in ('trader_cycle', 'shorts_cycle', 'winter_cycle') else job
            self.done.add('%s@%.0f' % (tag, slot))

    def _trim_history(self):
        if os.path.exists(self.files.history):
            lines = open(self.files.history).read().splitlines()
            if len(lines) > HISTORY_KEEP:
                with open(self.files.history, 'w') as f:
                    f.write('\n'.join(lines[-HISTORY_KEEP:]) + '\n')

    def _state(self):
        nxt = []
        now = self.now()
        for t, jobs, _ in self.schedule().day_slots(now.date()) + self.schedule().day_slots(
                now.date() + datetime.timedelta(days=1)):
            if t.timestamp() > now.timestamp() and len(nxt) < 5:
                nxt.append({'job': jobs[0], 'at': t.timestamp()})
        _write_json(self.files.state, {
            'pid': os.getpid(), 'started': self.started, 'heartbeat': time.time(), 'paused': self.paused,
            'reason': self.reason,
            'child': None if not self.child else {k: self.child[k] for k in ('job', 'slot', 'start', 'pid')},
            'last_run': self.last_run, 'next': nxt})

    # ---- children ----

    def _plan_day(self):
        """The Trading_Day of the current day trade plan (None without one)."""
        import csv
        from oca_common import paths
        path = os.path.join(paths.folder('screeners'), 'cip', 'reports', 'cip_daytrade_top10.csv')
        try:
            with open(path) as f:
                row = next(csv.DictReader(f), None)
        except OSError:
            return None
        return (row or {}).get('Trading_Day', '')[:10] or None

    def _spawn(self, job):
        here = os.path.dirname(os.path.abspath(__file__))
        run = os.path.normpath(os.path.join(here, '..', '..', 'automate', 'oca_run.sh'))
        os.makedirs(self.files.logs, exist_ok=True)
        log = os.path.join(self.files.logs, '%s_%s_%s.log' % (self.files.base, job, clock.to_et().strftime('%Y%m%d')))
        out = open(log, 'a')
        argv = [run] + (['--core', self.core] if self.core else []) + [job]
        return subprocess.Popen(argv, stdin=subprocess.DEVNULL, stdout=out, stderr=subprocess.STDOUT,
                                start_new_session=True, env=job_env())

    def _launch(self, job, slot, why):
        proc = self.runner(job)
        self.child = {'job': job, 'slot': slot, 'start': time.time(), 'pid': getattr(proc, 'pid', None),
                      'why': why, 'proc': proc}

    def _reap(self):
        if not self.child:
            return
        proc = self.child['proc']
        rc = proc.poll()
        if rc is None and time.time() - self.child['start'] > self.cfg.get('timeout_sec', 900):
            self._interrupt(proc)
            rc = proc.wait()
            self._log('%s timed out' % self.child['job'])
        if rc is None:
            return
        c = self.child
        self.last_run = {'job': c['job'], 'slot': c['slot'], 'start': c['start'], 'end': time.time(), 'rc': rc}
        self._history({**self.last_run, 'why': c['why']})
        self.child = None
        if rc not in (0, 2):          # a failed job ends its chain
            self.queue = []

    @staticmethod
    def _interrupt(proc):
        pid = getattr(proc, 'pid', None)
        try:
            if isinstance(pid, int) and pid > 1:
                os.killpg(pid, signal.SIGINT)
            else:
                proc.send_signal(signal.SIGINT)
        except (ProcessLookupError, PermissionError):
            pass

    # ---- controls ----

    def _controls(self):
        for name in sorted(os.listdir(self.files.control)):
            path = os.path.join(self.files.control, name)
            try:
                doc = json.load(open(path))
            except (OSError, ValueError):
                doc = {}
            try:
                os.unlink(path)
            except OSError:
                continue
            cmd = doc.get('cmd') or name.split('_', 1)[-1].split('.')[0]
            if cmd == 'pause':
                self.paused, self.reason = True, doc.get('reason', 'paused by hand')
            elif cmd == 'resume':
                self.paused, self.reason = False, ''
            elif cmd == 'reload':
                self.cfg_mtime = -1
            elif cmd == 'stop':
                self.stopping = True
            elif cmd == 'run' and doc.get('job') in JOBS:
                self.queue.append((doc['job'], time.time(), 'by hand'))

    # ---- the loop ----

    def due_slots(self, now):
        # compared as Unix times: aware datetimes in one ZoneInfo compare by wall time and ignore fold, which
        # skipped the second 01:xx hour of the fall-back night (oca_prod's parity check)
        sch = self.schedule()
        grace = self.cfg.get('catchup_min', 5) * 60
        n = now.timestamp()
        out = []
        for day in (now.date() - datetime.timedelta(days=1), now.date()):
            for t, jobs, tag in sch.day_slots(day):
                key = '%s@%.0f' % (tag, t.timestamp())
                if t.timestamp() > n or n - t.timestamp() > grace:
                    continue
                if key in self.done and tag != 'cycle':
                    continue
                out.append((t, jobs, key))
        # the flatten first; of the trader's 60 s cycles only the newest (a missed cycle is not worth catching up)
        cycles = sorted([x for x in out if x[2].startswith('cycle@')], key=lambda x: x[0].timestamp())
        if cycles and cycles[-1][2] in self.done:
            cycles = []                    # the newest cycle slot ran (maybe before a restart): none of the older
        if cycles and now.hour * 60 + now.minute >= _minutes(self.cfg.get('flatten_at', '23:55')):
            cycles = cycles + [None]       # from the flatten to midnight: no cycles at all (the new day's plan first)
        for x in cycles[:-1]:
            if x:
                self.done.add(x[2])
        out = [x for x in out if not x[2].startswith('cycle@')] + [c for c in cycles[-1:] if c]
        out.sort(key=lambda x: (0 if x[2].startswith('flatten@') else 1, x[0].timestamp()))
        return out

    def step(self):
        with open(self.files.heartbeat, 'a'):
            pass
        os.utime(self.files.heartbeat, None)
        self._hot_reload()
        self._controls()
        self._reap()
        now = self.now()
        trader = self.name.startswith('oca_trader_manager')
        for t, jobs, key in self.due_slots(now):
            if self.child or self.queue:
                # the chain is busy: a cycle slot is dropped (the next one comes in a minute), others wait
                if trader and key.startswith('cycle'):
                    self.done.add(key)
                continue
            self.done.add(key)
            if self.paused and not key.startswith('flatten'):
                self._history({'job': jobs[0], 'slot': t.timestamp(), 'skipped': 'paused: %s' % self.reason})
                continue
            if trader and key.startswith('cycle'):
                pd = self.plan_day()
                if pd != now.date().isoformat():
                    continue          # no plan for today (or it is between the flatten and the new day's plan)
            why = 'schedule' if now.timestamp() - t.timestamp() < 60 else 'catch-up'
            self.queue = [(j, t.timestamp(), why) for j in jobs]
            break
        self._event_bus(now.timestamp())
        if not self.child and self.queue:
            job, slot, why = self.queue.pop(0)
            self._launch(job, slot, why)
        # forget the slot keys older than two days (no slot that old is due again; oca_prod manager.h prune_done). Before
        # 12/04 the set was cut to the 5,000 keys that sort last at 20,000, which could drop a CIP slot run minutes ago
        # (it sorts before market_follow) and run its chain twice
        minute = int(now.timestamp() // 60)
        if minute != getattr(self, '_prune_minute', None):
            self._prune_minute = minute
            cutoff = now.timestamp() - 2 * 86400
            self.done = {k for k in self.done if _slot_time(k, now.timestamp()) >= cutoff}
        self._state()
        self.self_update(time.time())

    def self_update(self, now: float) -> None:
        """The code's own update (owner 12/23/2026: "add, change, or remove a core without a restart"): at a quiet
        moment, start again into the new code (oca_prod manager.h self_update's twin)."""
        if not self.program_updated or not self.reexec or self.child or self.queue or self.stopping:
            return
        tick = int(now // 10)
        if tick == self.update_tick:
            return
        self.update_tick = tick
        if self.cfg.get('reload_on_update', True) is False or not self.program_updated():
            return
        self._log('the code was updated: starting again into it (same pid; no slot runs twice)')
        self._state()
        self.reexec()
        self._log('could not start the new code; the old one keeps running until a restart')
        self.program_updated = None

    # the OSA event bus (owner 12/08: "OSA now has an event processor that goes directly to the cores the instant the
    # event hits"): a CIP manager with event_wake true in its config watches $OCA_OSA_BUS/wake (rewritten by OSA on every
    # event) and runs the event_wake job (the core's AI trade plan with the new events) at once, at most every
    # event_gap_sec (60); a wake while a job runs waits for it. The mtime at start is the baseline (a restart runs none).
    def _event_bus(self, now: float) -> None:
        if self._kind() != 'oca_cip_manager' or not self.cfg.get('event_wake'):
            return
        d = os.environ.get('OCA_OSA_BUS', '')
        if not d:
            return
        try:
            m = os.path.getmtime(os.path.join(d, 'wake'))
        except OSError:
            m = None
        if not self.bus_init:
            self.bus_init, self.bus_seen = True, m
            return
        if m is not None and (self.bus_seen is None or m > self.bus_seen):
            self.bus_seen, self.bus_pending = m, True
        if not self.bus_pending or self.child or self.queue or self.paused or self.stopping:
            return
        if now - self.bus_last < self.cfg.get('event_gap_sec', 60):
            return
        self.bus_pending, self.bus_last = False, now
        self.queue.append(('event_wake', now, 'osa event bus'))

    def loop(self):
        lock = open(self.files.lock, 'a+')
        if fcntl:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        lock.seek(0)
        lock.truncate()
        lock.write(str(os.getpid()))
        lock.flush()
        # slots already past when the manager starts are not re-run unless within the catch-up window
        signal.signal(signal.SIGTERM, lambda *a: setattr(self, 'stopping', True))
        # a start into new code: the pause it had (OCA_MGR_PAUSED, set by the reexec below) carries over
        if os.environ.get('OCA_MGR_PAUSED') is not None:
            self.paused, self.reason = True, os.environ['OCA_MGR_PAUSED']
        os.environ.pop('OCA_MGR_PAUSED', None)
        again = os.environ.pop('OCA_MGR_REEXEC', None) is not None
        self.program_updated, self.reexec = code_watch(), self._reexec_fn(lock)
        self._log('%s (pid %d, core %s)' % ('started again into new code' if again else 'started', os.getpid(),
                                            self.core or 'production'))
        while True:
            if self.stopping and not self.child:
                break
            if self.stopping:
                self.queue = []
            self.step()
            time.sleep(LOOP_SEC)
        self._log('stopped')
        self._state()


    def _reexec_fn(self, lock):
        argv = [sys.executable] + _argv(self.name, self.core)[1:] + ['loop']

        def reexec():
            if self.paused:
                os.environ['OCA_MGR_PAUSED'] = self.reason
            os.environ['OCA_MGR_REEXEC'] = '1'
            try:
                sys.stdout.flush()
                sys.stderr.flush()
                lock.close()                    # the new code takes the lock again
                os.execv(argv[0], argv)
            except OSError:
                pass
            os.environ.pop('OCA_MGR_PAUSED', None)
            os.environ.pop('OCA_MGR_REEXEC', None)
            try:                                # the exec failed: hold the lock again
                lk = open(self.files.lock, 'a+')
                if fcntl:
                    fcntl.flock(lk, fcntl.LOCK_EX | fcntl.LOCK_NB)
                self._lock = lk
            except OSError:
                pass
        return reexec


def _code_files():
    here = os.path.dirname(os.path.abspath(__file__))
    out = []
    for d in (here, os.path.join(os.path.dirname(here), 'oca_common')):
        try:
            out += [os.path.join(d, n) for n in sorted(os.listdir(d)) if n.endswith('.py')]
        except OSError:
            pass
    return out


def _code_sig(files):
    sig = []
    for f in files:
        try:
            st = os.stat(f)
            sig.append((f, st.st_ino, st.st_mtime_ns, st.st_size))
        except OSError:
            sig.append((f, None))
    return tuple(sig)


def code_watch(files=None):
    """A check that says True once the manager's code files (files, else oca_managers/ and oca_common/ as they are at
    each check) differ from their start and look the same on two checks in a row (a copy still being written waits)."""
    listed = (lambda: files) if files is not None else _code_files
    start = _code_sig(listed())
    seen = {'sig': start}

    def changed():
        now = _code_sig(listed())
        steady = now != start and now == seen['sig']
        seen['sig'] = now
        return steady
    return changed


# ---- process control ----

def _held(path):
    if fcntl is None or not os.path.exists(path):
        return False, None
    with open(path) as f:
        try:
            fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            txt = f.read().strip()
            return True, int(txt) if txt.isdigit() else None
        fcntl.flock(f, fcntl.LOCK_UN)
    return False, None


def heartbeat_age(files):
    try:
        return time.time() - os.path.getmtime(files.heartbeat)
    except OSError:
        return None


def _argv(name, core):
    base, rest = name.split('/', 1) if '/' in name else (name, '')
    a = [sys.executable, '-m', 'oca_managers.manager', base]
    if base == 'oca_hold_manager':
        a += ['--model', rest]
    if base == 'oca_trader_manager':
        api, mode = rest.split('/')
        a += ['--api', api, '--mode', mode]
    return a + (['--core', core] if core else [])


def supervise(name, core):
    files = Files(name)
    lock = open(files.supervisor, 'a+')
    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    lock.seek(0)
    lock.truncate()
    lock.write(str(os.getpid()))
    lock.flush()
    stop = {'now': False}
    signal.signal(signal.SIGTERM, lambda *a: stop.update(now=True))
    child = None
    while not stop['now']:
        if child is None or child.poll() is not None:
            child = subprocess.Popen(_argv(name, core) + ['loop'], stdin=subprocess.DEVNULL)
            time.sleep(3)
        age = heartbeat_age(files)
        if age is not None and age > HANG_SEC and child.poll() is None:
            child.kill()
            child.wait()
            child = None
            continue
        time.sleep(2)
    if child and child.poll() is None:
        child.terminate()           # the manager lets its running child finish, then exits
        child.wait()


def start(name, core, foreground=False):
    files = Files(name)
    held, pid = _held(files.supervisor)
    if held:
        print('already running (supervisor %s)' % pid)
        return 3
    try:
        os.unlink(os.path.join(files.root, 'stopped'))
    except OSError:
        pass
    if foreground:
        supervise(name, core)
        return 0
    if os.fork():
        print('started %s' % name)
        return 0
    os.setsid()
    if os.fork():
        os._exit(0)
    os.makedirs(files.logs, exist_ok=True)
    out = os.open(os.path.join(files.logs, files.base + '.log'), os.O_WRONLY | os.O_CREAT | os.O_APPEND)
    os.dup2(out, 1)
    os.dup2(out, 2)
    devnull = os.open(os.devnull, os.O_RDONLY)
    os.dup2(devnull, 0)
    supervise(name, core)
    os._exit(0)


def stop(name, wait=0):
    files = Files(name)
    held, pid = _held(files.supervisor)
    open(os.path.join(files.root, 'stopped'), 'w').close()      # the process check says 'stopped by hand'; ensure
    if not held or not pid:                                     # leaves it stopped (also when it was not running)
        print('not running (marked stopped)')
        return 0
    os.kill(pid, signal.SIGTERM)
    t0 = time.time()
    while wait and time.time() - t0 < wait and _held(files.supervisor)[0]:
        time.sleep(1)
    print('stopping (supervisor %d)' % pid)
    return 0


def ensure(name, core):
    """Cron's every-minute check: start the manager when it is not running, restart it when it hangs. A manager
    stopped by hand (var/<manager>/stopped, written by stop) stays stopped until `start`: the root move and any
    planned stop rely on it."""
    files = Files(name)
    held, pid = _held(files.supervisor)
    if not held:
        if os.path.exists(os.path.join(files.root, 'stopped')):
            print('stopped by hand: not started (run start to clear it)')
            return 0
        return start(name, core)
    age = heartbeat_age(files)
    if age is not None and age > HANG_SEC * 2:
        mgr = _held(files.lock)[1]
        for p in (pid, mgr):
            if p:
                try:
                    os.kill(p, signal.SIGKILL)
                except ProcessLookupError:
                    pass
        time.sleep(1)
        print('hung (heartbeat %.0fs): restarting' % age)
        return start(name, core)
    return 0


def send(name, cmd, **kw):
    files = Files(name)
    path = os.path.join(files.control, '%.6f_%s.json' % (time.time(), cmd))
    with open(path, 'w') as f:
        json.dump({'cmd': cmd, **kw}, f)
    print('sent %s' % cmd)
    return 0


def main(argv=None):
    p = argparse.ArgumentParser(prog='python3 -m oca_managers.manager')
    p.add_argument('manager', choices=['oca_cip_manager', 'oca_trader_manager', 'oca_hold_manager', 'oca_news_manager'])
    p.add_argument('--model', choices=['tam', 'fam'])
    p.add_argument('--api', default='coinbase')
    p.add_argument('--mode', default='virtual')
    p.add_argument('--core', default='')
    p.add_argument('cmd', choices=['ensure', 'start', 'stop', 'status', 'reload', 'run', 'pause', 'resume', 'loop'])
    p.add_argument('job', nargs='?')
    p.add_argument('--foreground', action='store_true')
    p.add_argument('--wait', type=int, default=0)
    p.add_argument('--json', action='store_true')
    args = p.parse_args(argv)
    if args.manager == 'oca_hold_manager' and not args.model:
        p.error('oca_hold_manager needs --model tam|fam')
    if args.manager == 'oca_trader_manager' and args.mode != 'virtual':
        print('refused: DEV trades virtual only (paper is the production core\'s, live is refused)')
        return 64
    name = name_of(args.manager, args.model, args.api, args.mode)
    if args.cmd == 'loop':
        Manager(name, args.core).loop()
        return 0
    if args.cmd == 'ensure':
        return ensure(name, args.core)
    if args.cmd == 'start':
        return start(name, args.core, args.foreground)
    if args.cmd == 'stop':
        return stop(name, args.wait)
    if args.cmd in ('reload', 'pause', 'resume'):
        return send(name, args.cmd)
    if args.cmd == 'run':
        if args.job not in JOBS:
            p.error('run needs a job: %s' % ', '.join(JOBS))
        return send(name, 'run', job=args.job)
    files = Files(name)
    held, pid = _held(files.supervisor)
    st = json.load(open(files.state)) if os.path.exists(files.state) else {}
    if args.json:
        print(json.dumps({'running': held, 'supervisor': pid, **st}, indent=1))
    else:
        age = heartbeat_age(files)
        print('%s: %s, heartbeat %s, paused %s, child %s, last %s' % (
            name, 'running (supervisor %s)' % pid if held else 'not running',
            '%.0fs ago' % age if age is not None else 'none', st.get('paused'), st.get('child'), st.get('last_run')))
    return 0


if __name__ == '__main__':
    sys.exit(main())
