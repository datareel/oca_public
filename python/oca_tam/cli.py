# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""Command line of OCA TAM (python3 -m oca_tam)."""

from __future__ import annotations

from . import __version__
from .model import TamModel, TamSettings

ABOUT = ('OCA TAM: the best 10 crypto swing trades (days to months) with an entry, average-down levels, sell points '
         'with dates and sell warnings, followed hour by hour; plus the same for every watch list under '
         'profiles/<user>.')


def main(argv=None, provider=None, now=None) -> int:
    from oca_hold.cli import main as hold_main
    return hold_main(TamModel, TamSettings, 'python3 -m oca_tam', ABOUT, f'OCA TAM {__version__}', argv, provider,
                     now)
