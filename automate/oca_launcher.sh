#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_launcher.sh: the OCA launcher (python/oca_monitor/launcher.py, Tk; osa_public's launcher carried over): one
# window of tiles that starts every oca_public Tk window, from $XDG_CONFIG_HOME/oca/oca_launcher.ini (written from
# automate/oca_launcher.example.ini on the first run). oca_prod has its own C++ launcher for the C++ windows.
#
#   automate/oca_launcher.sh [--config FILE] [--list | --check]
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh"
cd "${HERE}/../python" && exec "${OCA_PYTHON:-python3}" -m oca_monitor.launcher "$@"
