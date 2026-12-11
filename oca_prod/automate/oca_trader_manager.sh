#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_trader_manager.sh: the OCA trader process manager (C++, cpp/bin/oca_trader_manager; oca_public's Python twin has the same
# name, files and schedule). It starts the trader jobs (automate/oca_run.sh JOB) on its schedule, one at a time.
#
#   automate/oca_trader_manager.sh [--core NAME] [--api coinbase] [--mode virtual|paper|live_preview] ensure    (cron, every minute: start it unless it runs)
#   automate/oca_trader_manager.sh [--core NAME] [--api coinbase] [--mode virtual|paper|live_preview] start|stop|status [--json]|reload|pause|resume|run JOB|plan
#
# State $OCA_DATA/var/oca_trader_manager/<api>/<mode>/, config $OCA_DATA/etc/oca_trader_manager.json (virtual) or etc/oca_trader_manager/<api>/<mode>.json, log $OCA_DATA/logs/.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh"
BIN="${OCA_BIN}/oca_trader_manager"
[ -x "${BIN}" ] || { echo "ERROR - ${BIN} is not built (cmake --build cpp/build --target oca_trader_manager)"; exit 1; }
exec "${BIN}" "$@"
