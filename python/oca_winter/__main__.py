# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""python3 -m oca_winter cycle|status [--now UNIX]: the winter book (see winter.py)."""

import sys

from oca_winter.winter import main

if __name__ == '__main__':
    sys.exit(main())
