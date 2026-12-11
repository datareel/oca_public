# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
OCA settings files: JSON, read with defaults, written atomically. The keys are shared with oca_prod, so a
settings file works for the Python and the C++ program alike.

  load(path, defaults)    the file's values over the defaults; unknown keys are kept (a newer program may use them)
  save(path, values)      write to path.tmp, fsync, rename: a reader never sees half a file
"""

import copy
import json
import os
import tempfile


def load(path, defaults=None):
    values = copy.deepcopy(defaults) if defaults else {}
    if path and os.path.exists(path):
        with open(path, encoding='utf-8') as f:
            data = json.load(f)
        if not isinstance(data, dict):
            raise ValueError('%s: settings must be a JSON object' % path)
        values.update(data)
    return values


def save(path, values):
    folder = os.path.dirname(os.path.abspath(path))
    os.makedirs(folder, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix='.' + os.path.basename(path) + '.', suffix='.tmp', dir=folder)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8') as f:
            json.dump(values, f, indent=2, sort_keys=True)
            f.write('\n')
            f.flush()
            os.fsync(f.fileno())
        os.replace(tmp, path)
    except BaseException:
        if os.path.exists(tmp):
            os.unlink(tmp)
        raise
