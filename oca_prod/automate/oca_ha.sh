#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_ha.sh - the OCA production managers for the DRCM cluster resource (osaoca, /etc/drcm/resources/osa_oca_crontab.sh):
#
#   automate/oca_ha.sh stop [--wait N]   stop every OCA production manager (each waits for its running job, N s, 60)
#   automate/oca_ha.sh start             start them (each `start` clears a stopped-by-hand mark)
#   automate/oca_ha.sh status            one line per manager
#
# The managers: every active ensure line of automate/oca_prod.crontab (12/04: the production CIP manager) and every line of
# the managers list ($OCA_DATA/etc/oca_managers.list when it exists, else automate/oca_managers.list: the managers it supervises; before 12/04 their own crontab lines: the production core's trader, TAM, FAM and
# news managers and every other core's: personal 11/28 "All the OCA crons should be DRCM HA crons"), plus the oca_public
# DEV block's (${OCA_HA_DEV_CRONTAB}, default ~/git/oca_public/automate/oca_public_dev.crontab, run by that repo's
# wrappers) while the user crontab has that block (off since 11/28). A missing oca_prod.crontab falls back to the six
# production managers. On the primary the resource stops them for a DRCM standby and starts them after it; on the standby
# backup a takeover installs the failover cron file (its ensure lines start them through the node gate) and the
# failback stops them. Stopping a manager that is not running is a no-op. Exit 0 all done, 1 one or more failed (named
# on stderr). OCA_HA_CRONTAB / OCA_HA_DEV_CRONTAB name other templates (tests).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
export OCA_DATA=${OCA_DATA:-${OCA_PROD_DATA:-${HOME}/oca_data}}
CMD=${1:-}; shift || true
WAIT=60
[ "${1:-}" = "--wait" ] && { WAIT=${2:-60}; shift 2; }
# "DIR|wrapper args" for each active "automate/oca_<x>_manager.sh ARGS ensure" line of a template ('#' lines skipped)
from_crontab() {        # $1 template, $2 the automate/ dir its wrappers run from
    [ -r "$1" ] || return 1
    sed -n -E 's@^[^#].*/automate/(oca_[a-z_]+_manager\.sh)( [^&;|]*)? ensure.*@\1\2@p' "$1" | \
        sed -E 's/[[:space:]]+$//' | awk -v d="$2" '!seen[$0]++ { print d "|" $0 }'
}
# "DIR|wrapper args" for each oca_<x>_manager.sh line of automate/oca_managers.list (12/04: the managers the production CIP
# manager keeps running through automate/oca_supervise.sh; their crontab lines are gone)
from_list() {           # $1 the list, $2 the automate/ dir
    [ -r "$1" ] || return 1
    sed -E -e 's/#.*//' -e 's/[[:space:]]+$//' -e 's/^[[:space:]]+//' "$1" | grep -E '^oca_[a-z_]+_manager\.sh( |$)' | \
        awk -v d="$2" '!seen[$0]++ { print d "|" $0 }'
}
MANAGERS=()
if list=$(from_crontab "${OCA_HA_CRONTAB:-${HERE}/oca_prod.crontab}" "${HERE}") && [ -n "${list}" ]; then
    mapfile -t MANAGERS <<< "${list}"
    # the live list ($OCA_DATA/etc/oca_managers.list, 12/23: cores added / taken out with no restart) before the template
    LIVE_LIST=${HERE}/oca_managers.list
    [ -e "${OCA_DATA}/etc/oca_managers.list" ] && LIVE_LIST=${OCA_DATA}/etc/oca_managers.list
    if list=$(from_list "${OCA_HA_LIST:-${LIVE_LIST}}" "${HERE}") && [ -n "${list}" ]; then
        mapfile -t -O ${#MANAGERS[@]} MANAGERS <<< "${list}"
    fi
else
    for m in "oca_cip_manager.sh" "oca_trader_manager.sh --api coinbase --mode virtual" \
             "oca_trader_manager.sh --api coinbase --mode live_preview" "oca_hold_manager.sh --model tam" \
             "oca_hold_manager.sh --model fam" "oca_news_manager.sh"; do MANAGERS+=("${HERE}|${m}"); done
fi
# DEV only while the user crontab has the DEV block (owner 11/28: DEV is off, the workstation is overloaded), so a
# start after a standby never brings it back; OCA_HA_DEV_CRONTAB set by hand always counts.
DEV_TAB=${OCA_HA_DEV_CRONTAB:-${HOME}/git/oca_public/automate/oca_public_dev.crontab}
if [ -z "${OCA_HA_DEV_CRONTAB:-}" ] && ! crontab -l 2>/dev/null | grep -q '^[^#].*/git/oca_public/automate/oca_[a-z_]*_manager\.sh .*ensure'; then
    DEV_TAB=/dev/null/none
fi
if list=$(from_crontab "${DEV_TAB}" "$(dirname "${DEV_TAB}")") && [ -n "${list}" ]; then
    mapfile -t -O ${#MANAGERS[@]} MANAGERS <<< "${list}"
fi
rc=0
case "${CMD}" in
    stop|start|status)
        for e in "${MANAGERS[@]}"; do
            dir=${e%%|*}; m=${e#*|}
            read -r -a argv <<< "${m}"
            case "${CMD}" in
                stop)   out=$("${dir}/${argv[0]}" "${argv[@]:1}" stop --wait "${WAIT}" 2>&1) ;;
                start)  out=$(setsid "${dir}/${argv[0]}" "${argv[@]:1}" start > /dev/null 2>&1 < /dev/null & sleep 2; "${dir}/${argv[0]}" "${argv[@]:1}" status 2>&1 | head -1) ;;
                status) out=$("${dir}/${argv[0]}" "${argv[@]:1}" status 2>&1 | head -1) ;;
            esac
            [ "${dir}" = "${HERE}" ] || m="${dir%/automate}: ${m}"
            echo "${m}: ${out}"
            case "${CMD}:${out}" in
                stop:*stopping*|start:*"not running"*) echo "ERROR - oca_ha ${CMD}: ${m}: ${out}" >&2; rc=1 ;;
            esac
        done
        ;;
    *) sed -n '6,20p' "$0"; exit 64 ;;
esac
exit ${rc}
