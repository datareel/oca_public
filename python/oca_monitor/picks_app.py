# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA picks (Tk): the CIP day trade list with each pick's plan, what the trader did with it and its headlines (oca_prod cpp/oca_picks_app twin; records.py has the records, records_app.py the window).

    python3 -m oca_monitor.picks_app [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--days N] [--dump]
"""

import sys

from .records_app import main

if __name__ == '__main__':
    sys.exit(main('picks'))
