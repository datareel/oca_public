#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_restart_managers.sh: restart the five OCA process managers of a data root so they load new code (after
# `git pull --ff-only` + automate/oca_build.sh). Each one is stopped (it lets a running job finish its own way, as
# `stop` does) and started again at once, so cron's `ensure` never sees it stopped. DRY RUN unless --apply.
#
#   OCA_DATA=<root> automate/oca_restart_managers.sh [--apply]
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
APPLY=0
[ "${1:-}" = "--apply" ] && APPLY=1
[ -n "${OCA_DATA:-}" ] || { echo "ERROR - set OCA_DATA to the data root (e.g. the shadow root)"; exit 64; }
UNITS=("oca_cip_manager.sh" "oca_trader_manager.sh --api coinbase --mode virtual" "oca_hold_manager.sh --model tam"
       "oca_hold_manager.sh --model fam" "oca_news_manager.sh")
for u in "${UNITS[@]}"; do
    if [ ${APPLY} -eq 0 ]; then
        echo "would restart: $("${HERE}"/${u} status | head -1)"
        continue
    fi
    "${HERE}"/${u} stop
    # stop only signals: wait (up to 5 minutes, a running job finishes first) until it is really down, or `start`
    # would see it still running and do nothing, leaving it stopped (11/20 cutover)
    for i in $(seq 1 300); do "${HERE}"/${u} status | head -1 | grep -q "not running" && break; sleep 1; done
    "${HERE}"/${u} start
    "${HERE}"/${u} status | head -1
done
[ ${APPLY} -eq 0 ] && echo "DRY RUN - run with --apply to restart them."
exit 0
