# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
File helpers (from OSA). Every file is written to a temporary name first and then renamed, so
the web pages never read a half written file.
"""

from __future__ import annotations

import contextlib
import logging
import os
import re
import tempfile
from pathlib import Path

import pandas as pd

log = logging.getLogger('oca_cip.storage')
STAMP_RE = re.compile(r'_(\d{8}_\d{6})\.(csv|png|html)$')


def atomic_write_text(path: Path, text: str) -> Path:
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix=f'.{path.name}.', dir=path.parent)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8', newline='') as handle:
            handle.write(text)
        os.chmod(tmp, 0o644)   # readable by the web server
        os.replace(tmp, path)
    except BaseException:
        with contextlib.suppress(OSError):
            os.unlink(tmp)
        raise
    return path


def atomic_write_csv(df: pd.DataFrame, path: Path) -> Path:
    return atomic_write_text(path, df.to_csv(index=False, lineterminator='\n'))


@contextlib.contextmanager
def run_lock(root: Path):
    """Stops two runs writing the same files at the same time. Raises BlockingIOError if busy."""
    root.mkdir(parents=True, exist_ok=True)
    lock_path = root / '.oca_cip.lock'
    handle = open(lock_path, 'a+')
    try:
        try:
            import fcntl
            fcntl.flock(handle.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        except ImportError:   # Windows: no advisory locks, run unlocked
            pass
        handle.seek(0)
        handle.truncate()
        handle.write(str(os.getpid()))
        handle.flush()
        yield lock_path
    finally:
        handle.close()


def prune_runs(directory: Path, keep: int, store: Path | None = None) -> int:
    """
    Keeps the files of the newest `keep` run stamps in `directory`; the files of older runs are
    MOVED to `store` instead of being deleted, so the full run history is kept and nothing is lost.
    CIP always prunes its own 'archive' folders (reports/, watchlists/, validation/), which the
    uploads already exclude from the website, so `store` defaults to a 'history' subfolder there -
    out of the way of the globs that read the recent runs, but still on disk. automate/oca_archive.sh
    gzips this history once it is a week old (nothing is deleted). Returns the number of files moved.
    """
    if keep <= 0 or not directory.is_dir():
        return 0
    store = store if store is not None else directory / 'history'
    by_stamp: dict[str, list[Path]] = {}
    for path in directory.iterdir():
        m = STAMP_RE.search(path.name)
        if m and path.is_file():
            by_stamp.setdefault(m.group(1), []).append(path)
    old_stamps = sorted(by_stamp)[:-keep]
    if old_stamps:
        store.mkdir(parents=True, exist_ok=True)
    moved = 0
    for stamp in old_stamps:
        for path in by_stamp[stamp]:
            try:
                os.replace(path, store / path.name)
                moved += 1
            except OSError as error:
                log.warning("could not archive %s: %s", path, error)
    return moved
