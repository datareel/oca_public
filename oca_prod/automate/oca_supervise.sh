#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_supervise.sh - keep the OCA production managers running: `<wrapper> ARGS ensure` for every line of
# automate/oca_managers.list (owner 12/04/2026: "fold the every-minute cron jobs into the SIP/TAM/FAM managers").
#
#   automate/oca_supervise.sh            (the production CIP manager starts it once a minute; by hand: the same)
#   automate/oca_supervise.sh --list     the wrapper lines it would ensure, nothing run
#
# It asks the DRCM node gate once (${DRTRADE_GATE}, the same check each crontab line used to make: no ensure on the
# standby or while a failback sync waits), then runs each ensure one after another, each limited to 120 s. An ensure
# prints only when it starts or restarts a manager; those lines go to $OCA_DATA/logs/oca_supervise.log with the time.
# Off: touch $OCA_DATA/etc/oca_supervise.off (the CIP manager then starts nothing; put the ensure lines back in cron).
# OCA_SUPERVISE_LIST names another list (tests). Exit 0 always but for a bad list (1).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
export OCA_DATA=${OCA_DATA:-${OCA_PROD_DATA:-${HOME}/oca_data}}
LIST=${OCA_SUPERVISE_LIST:-${HERE}/oca_managers.list}
LOG=${OCA_DATA}/logs/oca_supervise.log
[ -r "${LIST}" ] || { echo "ERROR - ${LIST}: not readable" >&2; exit 1; }
lines() { sed -E -e 's/#.*//' -e 's/[[:space:]]+$//' -e '/^[[:space:]]*$/d' "${LIST}"; }
if [ "${1:-}" = "--list" ]; then lines; exit 0; fi
[ -e "${OCA_DATA}/etc/oca_supervise.off" ] && exit 0
# the gate: cron's DRTRADE_GATE, else osa_prod's (a manager started by oca_ha.sh may not have the crontab variable)
GATE=${DRTRADE_GATE:-${HOME}/git/osa_prod/automate/drtrade_node_gate.sh}
[ -x "${GATE}" ] || GATE=true
"${GATE}" oca_supervise.sh || exit 0
while read -r -a argv; do
    [ ${#argv[@]} -gt 0 ] || continue
    case "${argv[0]}" in oca_*_manager.sh) ;; *) echo "$(date '+%F %T') skipped (not an oca manager wrapper): ${argv[*]}" >> "${LOG}"; continue ;; esac
    out=$(timeout 120 "${HERE}/${argv[0]}" "${argv[@]:1}" ensure 2>&1 < /dev/null); rc=$?
    if [ -n "${out}" ] || [ ${rc} -ne 0 ]; then
        printf '%s %s ensure: rc %s %s\n' "$(date '+%F %T')" "${argv[*]}" "${rc}" "$(printf '%s' "${out}" | tr '\n' ' ')" >> "${LOG}"
    fi
done < <(lines)
exit 0
