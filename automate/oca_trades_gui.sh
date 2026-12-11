#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_trades_gui.sh: the OCA trades window: one trader's positions and results (python/oca_monitor/trades_app.py, Tk; oca_prod's C++ twin carried over).
#
#   automate/oca_trades_gui.sh [--data DIR] [--core NAME] [--mode MODE] [--dump]
#
# It shows production and every dev core (the picker); the trading actions change virtual traders only.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh"
cd "${HERE}/../python" && exec "${OCA_PYTHON:-python3}" -m oca_monitor.trades_app "$@"
