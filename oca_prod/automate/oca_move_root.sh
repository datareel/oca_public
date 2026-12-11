#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_move_root.sh: give the live OCA data root the ~/oca_data name (owner 11/20: one data directory, called oca_data).
# DRY RUN unless --apply. In order:
#   1. stop the oca_prod managers (6 units) and the oca_public DEV managers (core dev, 5 units), then wait until no
#      manager or job holds a lock (var/<manager>/lock, proc/*.lock, and the same under cores/*)
#   2. the old ~/oca_data (open_crypto's, retired 11/20) -> ~/oca_data.open_crypto_<stamp>   (kept as its archive)
#   3. FROM (oca_prod_data) -> ~/oca_data, FROM left as a symbolic link to it (cron's ensure lines still name it until 4)
#   4. the OCA_PROD crontab block again with the root ~/oca_data (oca_prod_install.sh: OCA_PROD_DATA left commented,
#      so oca_prod and oca_public both use ~/oca_data); every other crontab line is kept
#   5. start the managers again (oca_prod's on ~/oca_data, oca_public's core dev inside it)
# The DRCM sync list already mirrors ~/oca_data, so the backup follows with no change.
# Undo: the same with --from ~/oca_data --to <the old folder>, then the old folder back by hand.
#
#   automate/oca_move_root.sh --from ~/oca_prod_data [--apply]
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
FROM="" TO="${HOME}/oca_data" APPLY=0
while [ $# -gt 0 ]; do
    case "$1" in --from) FROM=$2; shift 2 ;; --to) TO=$2; shift 2 ;; --apply) APPLY=1; shift ;; *) echo "unknown option $1"; exit 64 ;; esac
done
[ -n "${FROM}" ] && [ -d "${FROM}" ] || { echo "ERROR - --from must be the current live root"; exit 64; }
[ "${FROM%/}" != "${TO%/}" ] || { echo "ERROR - --from and --to are the same"; exit 64; }
say() { if [ ${APPLY} -eq 1 ]; then echo "$*"; else echo "DRY RUN: $*"; fi; }
STAMP=$(date +%Y%m%d_%H%M%S)
PUB=${HOME}/git/oca_public/automate
PROD_UNITS=("oca_cip_manager.sh" "oca_trader_manager.sh --api coinbase --mode virtual" "oca_trader_manager.sh --api coinbase --mode live_preview"
            "oca_hold_manager.sh --model tam" "oca_hold_manager.sh --model fam" "oca_news_manager.sh")
DEV_UNITS=("oca_cip_manager.sh --core dev" "oca_trader_manager.sh --core dev --mode virtual" "oca_hold_manager.sh --core dev --model tam"
           "oca_hold_manager.sh --core dev --model fam" "oca_news_manager.sh --core dev")
held_locks() {     # lock files some job still holds
    local f n=0
    for f in "$1"/proc/*.lock "$1"/cores/*/proc/*.lock "$1"/var/oca_*_manager*/lock "$1"/var/oca_*_manager*/*/lock "$1"/var/oca_*_manager*/*/*/lock \
             "$1"/cores/*/var/oca_*_manager*/lock "$1"/cores/*/var/oca_*_manager*/*/lock "$1"/cores/*/var/oca_*_manager*/*/*/lock; do
        [ -f "${f}" ] || continue
        flock -n "${f}" true 2>/dev/null || { n=$((n + 1)); echo "  still running: ${f}" >&2; }
    done
    echo ${n}
}
say "stop the oca_prod managers on ${FROM} and the oca_public DEV managers (core dev)"
if [ ${APPLY} -eq 1 ]; then
    for u in "${PROD_UNITS[@]}"; do OCA_DATA="${FROM}" "${HERE}"/${u} stop; done
    for u in "${DEV_UNITS[@]}"; do OCA_PROD_DATA="${FROM}" OCA_DATA= OCAdata= "${PUB}"/${u} stop 2>&1 | tail -1; done
    for i in $(seq 1 120); do [ "$(held_locks "${FROM}" 2>/dev/null)" = "0" ] && break; sleep 5; done
    [ "$(held_locks "${FROM}")" = "0" ] || { echo "ERROR - jobs still running after 10 minutes: nothing moved; start the managers again"; exit 1; }
fi
if [ -e "${TO}" ]; then
    say "move the old ${TO} to ${TO}.open_crypto_${STAMP} (kept)"
    [ ${APPLY} -eq 1 ] && mv -T "${TO}" "${TO}.open_crypto_${STAMP}"
fi
say "move ${FROM} to ${TO}, and leave ${FROM} as a symbolic link to it"
# the link keeps cron's ensure lines (still naming FROM until step 4) on the moved root, where the stopped managers stay
# stopped; without it a minute's ensure would start fresh managers on an empty FROM
# mv -T: never into a folder that appeared meanwhile (a DEV ensure line names ~/oca_data); then it stops instead
[ ${APPLY} -eq 1 ] && { mv -T "${FROM}" "${TO}" || { echo "ERROR - ${TO} appeared: nothing moved; start the managers again"; exit 1; }; } && ln -s "${TO}" "${FROM%/}"
say "the OCA_PROD crontab block with the root ${TO}"
if [ ${APPLY} -eq 1 ]; then "${HERE}/oca_prod_install.sh" --root "${TO}" --apply | tail -2; else "${HERE}/oca_prod_install.sh" --root "${TO}" | grep -E "OCA_PROD_DATA|block" | head -3; fi
say "start the managers on ${TO}"
if [ ${APPLY} -eq 1 ]; then
    for u in "${PROD_UNITS[@]}"; do OCA_DATA="${TO}" "${HERE}"/${u} start; done
    for u in "${DEV_UNITS[@]}"; do env -u OCA_PROD_DATA -u OCA_DATA -u OCAdata "${PUB}"/${u} start 2>&1 | tail -1; done
    echo "Done. Check: OCA_DATA=${TO} ${HERE}/../cpp/bin/oca_ops check"
else
    echo "Nothing changed. Run again with --apply."
fi
