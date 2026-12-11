#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_trader_manager.sh: the OCA trader process manager (python/oca_managers/manager.py has the schedule and files).
# Cron runs only:  * * * * *  automate/oca_trader_manager.sh --core dev ensure
#
#   automate/oca_trader_manager.sh [--core NAME] [--api coinbase] [--mode virtual] ensure|start [--foreground]|stop [--wait S]|status [--json]|reload|run JOB|pause|resume
#
# Like oca_run.sh it refuses the main data root (production oca_prod's) unless OCA_ALLOW_MAIN=1.
# Exit: 0 ok, 3 already running, 64 refused. NOTICE: data analysis only, not financial advice.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/oca_manager_env.sh" "$@" || exit $?
exec "${PY}" -m oca_managers.manager oca_trader_manager "${ARGS[@]}"
