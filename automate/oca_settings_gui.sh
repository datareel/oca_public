#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_settings_gui.sh: the OCA settings window (python/oca_trader/settings_gui.py) on a core's trade_settings.json.
#
#   automate/oca_settings_gui.sh [--core dev]
#
# Like the managers it refuses the main data root (production oca_prod's) unless OCA_ALLOW_MAIN=1.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/oca_manager_env.sh" "$@" || exit $?
cd "${HERE}/../python" && exec "${PY}" -m oca_trader.settings_gui
