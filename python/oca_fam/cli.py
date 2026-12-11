# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Command line of OCA FAM (python3 -m oca_fam)."""

from __future__ import annotations

from . import __version__
from .model import FamModel, FamSettings

ABOUT = ('OCA FAM: the best 10 crypto long holds (months to years) with an accumulation zone, average-down levels, '
         'sell points with dates and sell warnings, followed hour by hour; plus the same for every watch list under '
         'profiles/<user>.')


def main(argv=None, provider=None, now=None) -> int:
    from oca_hold.cli import main as hold_main
    return hold_main(FamModel, FamSettings, 'python3 -m oca_fam', ABOUT, f'OCA FAM {__version__}', argv, provider,
                     now)
