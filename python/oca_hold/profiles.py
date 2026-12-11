# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
User profiles and their watch lists, for the TAM / FAM watch list analysis.

  ~/oca_data/etc/profiles.dat                         extra user names, one per line (# starts a comment)
  ~/oca_data/profiles/<user>/watchlists/<list>.txt    coins, one or more per line (BTC, SOL-USD ...),
                                                      '# NAME:<title>' and '# PROC:YES|NO' header lines
  ~/oca_data/profiles/<user>/reports/<tam|fam>/       what the models write for each list

The default user is opencrypto ($OCAdefault_profile). A list with '# PROC:NO' is skipped.
"""

from __future__ import annotations

import logging
import os
import re
from dataclasses import dataclass, field
from pathlib import Path

from oca_cip.config import normalize_product

log = logging.getLogger('oca_hold.profiles')

DEFAULT_USER = 'opencrypto'
NAME_RE = re.compile(r'^[A-Za-z0-9][A-Za-z0-9_.-]{0,63}$')


@dataclass
class WatchList:
    user: str
    stem: str                  # file name without .txt: the name of the report files
    name: str                  # the '# NAME:' title, else the file name
    products: list = field(default_factory=list)
    bad: list = field(default_factory=list)


def default_user() -> str:
    name = os.environ.get('OCAdefault_profile') or DEFAULT_USER
    return name if NAME_RE.match(name) else DEFAULT_USER


def users(root: Path) -> list[str]:
    """The default user first, then the users of etc/profiles.dat and the folders under profiles/."""
    names = [default_user()]
    listing = root / 'etc' / 'profiles.dat'
    if listing.is_file():
        for line in listing.read_text(encoding='utf-8', errors='replace').splitlines():
            word = line.split('#', 1)[0].strip()
            if word:
                names.append(word)
    folder = root / 'profiles'
    if folder.is_dir():
        names += sorted(p.name for p in folder.iterdir() if p.is_dir())
    out = []
    for name in names:
        if NAME_RE.match(name) and name not in out:
            out.append(name)
    return out


def read_watchlist(path: Path, user: str) -> WatchList | None:
    """A watch list file, or None when it says # PROC:NO."""
    wl = WatchList(user=user, stem=path.stem, name=path.stem.replace('_', ' '))
    for line in path.read_text(encoding='utf-8', errors='replace').splitlines():
        text = line.strip()
        if text.startswith('#'):
            m = re.match(r'#\s*(NAME|PROC)\s*:\s*(.*)$', text, re.IGNORECASE)
            if m and m.group(1).upper() == 'NAME' and m.group(2).strip():
                wl.name = m.group(2).strip()
            elif m and m.group(1).upper() == 'PROC' and m.group(2).strip().upper().startswith('NO'):
                return None
            continue
        for word in text.split('#', 1)[0].replace(',', ' ').split():
            try:
                product = normalize_product(word)
            except ValueError:
                wl.bad.append(word)
                continue
            if product not in wl.products:
                wl.products.append(product)
    return wl


def watchlists(root: Path, only_user: str | None = None) -> list[WatchList]:
    """Every watch list to analyze, user by user."""
    out = []
    for user in users(root):
        if only_user and user != only_user:
            continue
        folder = root / 'profiles' / user / 'watchlists'
        if not folder.is_dir():
            continue
        for path in sorted(folder.glob('*.txt')):
            if not NAME_RE.match(path.stem):
                log.warning("skipping watch list %s: use letters, digits, _ . - in the file name", path)
                continue
            try:
                wl = read_watchlist(path, user)
            except OSError as error:
                log.warning("cannot read watch list %s: %s", path, error)
                continue
            if wl is None:
                continue
            if wl.bad:
                log.warning("watch list %s: ignored %s", path, ', '.join(wl.bad))
            if wl.products:
                out.append(wl)
    return out


def report_dir(root: Path, user: str, model: str) -> Path:
    return root / 'profiles' / user / 'reports' / model
