# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The process check: PASS / WARN / FAIL / INFO lines about the jobs of one data root (a core's), written to
$OCAproc/oca_process_check.json and printed. Rolling and 24/7 (crypto has no closed market):

  job stamps    $OCAproc/<job>.last (oca_run.sh writes it after a good run) against each job's expected period
  managers      one line per process manager: its heartbeat age (or stopped by hand)
  kill switch   $OCA_DATA/trading/KILL
  virtual book  the account file exists, cash above the capital floor (virtual_cash x goal_min_capital_pct)
  log errors    'Traceback' or ' ERROR ' lines in the logs of the last hour (a coin skipped for too little
                history is not an error, open_crypto's rule)
  disk          free space of the data root
  settings      a refused model settings file (var/oca_settings_problems.json, oca_common/model_settings.py): WARN
"""

from __future__ import annotations

import datetime
import glob
import json
import os
import re
import shutil
import time

from oca_common import paths

JOBS = {   # area: (warn after seconds, fail after seconds)
    'market_follow': (15 * 60, 60 * 60),
    'cip': (40 * 60, 2 * 3600), 'trader': (15 * 60, 60 * 60), 'news': (40 * 60, 3 * 3600),
    'shorts': (15 * 60, 60 * 60), 'tam': (2 * 3600, 6 * 3600), 'fam': (5 * 3600, 12 * 3600), 'validate': (26 * 3600, 50 * 3600),
    'patterns': (8 * 86400, 15 * 86400),
}
PASS, WARN, FAIL, INFO = 'PASS', 'WARN', 'FAIL', 'INFO'
# the stamps of an area (oca_run.sh writes <job>.last): the newest counts (the managers run trader_cycle and
# shorts_cycle, never 'trader' / 'shorts': oca_prod's end-to-end run found the area never stamped)
STAMPS = {'market_follow': ('market_follow',), 'cip': ('cip',), 'trader': ('trader_cycle', 'trader'),
          'shorts': ('shorts_cycle', 'shorts')}


# "<job> start YYYY-MM-DD HH:MM:SS" opens a run in a day log; a manager log line starts with its own time
_RUN_START = re.compile(r'^\S+ start (\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)')
_LINE_TIME = re.compile(r'^(\d{4}-\d\d-\d\d \d\d:\d\d:\d\d)')


def _age(stamp, now):
    """Seconds from a local 'YYYY-MM-DD HH:MM:SS' to now (an unreadable time counts as recent)."""
    try:
        return now - time.mktime(time.strptime(stamp, '%Y-%m-%d %H:%M:%S'))
    except ValueError:
        return 0


def _line(level, area, text):
    return {'level': level, 'area': area, 'text': text}


def manager_lines(env=None, now=None):
    """One line per process manager (oca_prod's rule): every var/**/<..._manager..>/state.json folder up to depth 3,
    area = the folder relative to var. A 'stopped' file: INFO; no heartbeat: WARN; heartbeat over 600 s: FAIL, over
    180 s: WARN, else PASS."""
    now = now or time.time()
    var = paths.folder('var', env)
    found = []
    for depth in (1, 2, 3):
        for st in glob.glob(os.path.join(var, *(['*'] * depth), 'state.json')):
            d = os.path.dirname(st)
            rel = os.path.relpath(d, var)
            if '_manager' in rel.split(os.sep)[0]:
                found.append((rel, d))
    out = []
    for rel, d in sorted(set(found)):
        if os.path.exists(os.path.join(d, 'stopped')):
            out.append(_line(INFO, rel, 'stopped by hand (start it to resume)'))
            continue
        hb = os.path.join(d, 'heartbeat')
        if not os.path.exists(hb):
            out.append(_line(WARN, rel, 'no heartbeat yet'))
            continue
        age = int(now - os.path.getmtime(hb))
        level = FAIL if age > 600 else WARN if age > 180 else PASS
        out.append(_line(level, rel, 'heartbeat %d seconds ago' % age))
    return out


def check(env=None, now=None, jobs=None):
    now = now or time.time()
    proc, logs = paths.folder('proc', env), paths.folder('logs', env)
    out = []
    for job, (warn, fail) in (jobs or JOBS).items():
        stamps = [os.path.join(proc, '%s.last' % n) for n in STAMPS.get(job, (job,))]
        stamps = [p for p in stamps if os.path.exists(p)]
        if not stamps:
            out.append(_line(INFO, job, 'no good run yet'))
            continue
        times, bad = [], None
        for p in stamps:
            try:
                times.append(int(open(p).read().strip()))
            except ValueError:
                bad = p
        if bad:
            out.append(_line(FAIL, job, 'unreadable stamp %s' % bad))
            continue
        age = now - max(times)
        level = FAIL if age > fail else WARN if age > warn else PASS
        out.append(_line(level, job, 'last good run %.0f minutes ago' % (age / 60)))
    out += manager_lines(env, now)
    kill = os.path.join(paths.folder('trading', env), 'KILL')
    out.append(_line(FAIL, 'kill switch', 'tripped: %s' % open(kill).read().strip()[:200]) if os.path.exists(kill)
               else _line(PASS, 'kill switch', 'clear'))
    acct = os.path.join(paths.folder('trading', env), 'coinbase', 'virtual', 'account.json')
    if os.path.exists(acct):
        try:
            a = json.load(open(acct))
            floor = 0.25 * (a.get('start_cash') or 0)
            out.append(_line(FAIL if a.get('cash', 0) < floor else PASS, 'virtual account',
                             'cash %.2f of %.2f start' % (a.get('cash', 0), a.get('start_cash') or 0)))
        except ValueError:
            out.append(_line(FAIL, 'virtual account', 'unreadable %s' % acct))
    else:
        out.append(_line(INFO, 'virtual account', 'none yet'))
    bad = []
    for f in glob.glob(os.path.join(logs, '*.log')):
        if now - os.path.getmtime(f) > 3600:
            continue
        with open(f, errors='replace') as fh:
            recent = True
            for line in fh:
                # a day log holds many runs: only the runs that started in the last hour count ("<job> start
                # YYYY-MM-DD HH:MM:SS" opens a run); a line with its own leading time (the managers' long-lived
                # logs) counts only when that time is in the last hour (12/11/2026, the C++ check's twin)
                m = _RUN_START.match(line)
                if m:
                    recent = _age(m.group(1), now) <= 3600
                line_recent = recent
                m = _LINE_TIME.match(line)
                if m:
                    line_recent = _age(m.group(1), now) <= 3600
                if not line_recent:
                    continue
                if ('Traceback' in line or ' ERROR ' in line) and 'hourly bars, need at least' not in line \
                        and 'ERROR not configured' not in line:      # a news provider without its key
                    bad.append('%s: %s' % (os.path.basename(f), line.strip()[:160]))
    out.append(_line(WARN if bad else PASS, 'logs', ('%d error lines in the last hour; first: %s' % (len(bad), bad[0]))
                     if bad else 'no errors in the last hour'))
    probs = os.path.join(paths.folder('var', env), 'oca_settings_problems.json')
    try:
        doc = json.load(open(probs)) if os.path.exists(probs) else {}
    except (OSError, ValueError):
        doc = {'oca_settings_problems.json': {'error': 'unreadable'}}
    for name, p in sorted((doc or {}).items()):
        out.append(_line(WARN, 'settings', '%s.json refused (the defaults are used): %s' % (name, p.get('error'))))
    if not doc:
        out.append(_line(PASS, 'settings', 'model settings files good (etc/oca_cip.json, oca_tam.json, oca_fam.json)'))
    root = paths.data_root(env)
    if os.path.isdir(root):
        free = shutil.disk_usage(root).free / 2 ** 30
        out.append(_line(FAIL if free < 2 else WARN if free < 10 else PASS, 'disk', '%.1f GB free' % free))
    return {'generated': datetime.datetime.fromtimestamp(now, datetime.timezone.utc).isoformat(timespec='seconds'),
            'data': root, 'worst': next((lv for lv in (FAIL, WARN, PASS) if any(x['level'] == lv for x in out)), INFO),
            'checks': out}


def write(doc, env=None):
    proc = paths.folder('proc', env)
    os.makedirs(proc, exist_ok=True)
    path = os.path.join(proc, 'oca_process_check.json')
    tmp = path + '.tmp'
    with open(tmp, 'w') as f:
        json.dump(doc, f, indent=1)
    os.replace(tmp, path)
    return path
