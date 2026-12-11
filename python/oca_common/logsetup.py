# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
OCA logging: one line per event, ET time stamp, node and program name, to stderr and optionally to a file
under OCA logs (logs/ is temporary and not backed up; durable records go to the databases).
"""

import logging
import os

from . import clock, paths

FORMAT = '%(asctime)s %(node)s %(name)s %(levelname)s %(message)s'


class _Formatter(logging.Formatter):
    def __init__(self, node):
        super().__init__(FORMAT)
        self.node = node

    def format(self, record):
        record.node = self.node
        return super().format(record)

    def formatTime(self, record, datefmt=None):
        import datetime
        return clock.stamp(datetime.datetime.fromtimestamp(record.created, clock.UTC))


def setup(name, logfile=None, level=logging.INFO, env=None):
    """A logger for program `name`. logfile: a name under OCA logs/, or an absolute path, or None."""
    log = logging.getLogger(name)
    log.setLevel(level)
    log.propagate = False
    for h in list(log.handlers):
        log.removeHandler(h)
    fmt = _Formatter(paths.node(env))
    err = logging.StreamHandler()
    err.setFormatter(fmt)
    log.addHandler(err)
    if logfile:
        path = logfile if os.path.isabs(logfile) else os.path.join(paths.folder('logs', env), logfile)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        fh = logging.FileHandler(path, encoding='utf-8')
        fh.setFormatter(fmt)
        log.addHandler(fh)
    return log
