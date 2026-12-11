#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_journal_gui.sh: the OCA trading journal: trades, fills, lessons, refusals, missed wins, loss reviews by day (python/oca_monitor/journal_app.py, Tk; oca_prod's C++ twin carried over). Read only.
#
#   automate/oca_journal_gui.sh [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--days N] [--dump]
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh"
cd "${HERE}/../python" && exec "${OCA_PYTHON:-python3}" -m oca_monitor.journal_app "$@"
