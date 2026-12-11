# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The OCA news learning (Tk): every coin that moved 15% or more in a day, whether the news saw it coming, the catalysts, words and sources (oca_prod cpp/oca_learn twin; records.py has the records, records_app.py the window).

    python3 -m oca_monitor.learn_app [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--days N] [--dump]
"""

import sys

from .records_app import main

if __name__ == '__main__':
    sys.exit(main('learn'))
