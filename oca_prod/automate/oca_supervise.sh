#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_supervise.sh - keep the OCA production managers running: `<wrapper> ARGS ensure` for every line of the managers
# list (owner 12/04/2026: "fold the every-minute cron jobs into the SIP/TAM/FAM managers"), and follow the list's changes
# with no restart (owner 12/23/2026: "add, change, or remove a core without a restart").
#
#   automate/oca_supervise.sh            (the production CIP manager starts it once a minute; by hand: the same)
#   automate/oca_supervise.sh --list     the wrapper lines it would ensure, nothing run
#   automate/oca_supervise.sh --file     the list file it reads
#
# The list: $OCA_DATA/etc/oca_managers.list when it exists (the live list: automate/oca_core.sh writes it, a person may
# edit it; it syncs to the backup node with the rest of etc/), else automate/oca_managers.list (the template).
# It asks the DRCM node gate once (${DRTRADE_GATE}, the same check each crontab line used to make: no ensure on the
# standby or while a failback sync waits), then compares the list with the one it ran last ($OCA_DATA/var/oca_supervise/
# listed): a line taken out gets `stop` (the manager ends after its running job), a new line gets `start` (that also
# clears a stopped-by-hand mark), every other line gets `ensure`; each limited to 120 s. A list with no manager line stops
# nothing (a list emptied by mistake must not stop OCA). Lines are compared by wrapper and options in any order. A
# wrapper that prints, and every stop / start, go to $OCA_DATA/logs/oca_supervise.log with the time.
# Off: touch $OCA_DATA/etc/oca_supervise.off (read every minute: the CIP manager then starts nothing; put the ensure
# lines back in cron). OCA_SUPERVISE_LIST names another list (tests). Exit 0 always but for a bad list (1).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
export OCA_DATA=${OCA_DATA:-${OCA_PROD_DATA:-${HOME}/oca_data}}
if [ -n "${OCA_SUPERVISE_LIST:-}" ]; then LIST=${OCA_SUPERVISE_LIST}
elif [ -e "${OCA_DATA}/etc/oca_managers.list" ]; then LIST=${OCA_DATA}/etc/oca_managers.list
else LIST=${HERE}/oca_managers.list; fi
LOG=${OCA_DATA}/logs/oca_supervise.log
SEEN=${OCA_DATA}/var/oca_supervise/listed
[ "${1:-}" = "--file" ] && { echo "${LIST}"; exit 0; }
[ -r "${LIST}" ] || { echo "ERROR - ${LIST}: not readable" >&2; exit 1; }
lines() { sed -E -e 's/#.*//' -e 's/[[:space:]]+/ /g' -e 's/^ //' -e 's/ $//' -e '/^$/d' "${LIST}"; }
# a line's identity: the wrapper, then its "--option value" pairs sorted (the same manager in another order is the same)
key() { awk '{ k = $1; n = 0; for(i = 2; i <= NF; i++) { if($i ~ /^--/ && i < NF && $(i+1) !~ /^--/) { p[++n] = $i " " $(i+1); i++ } else p[++n] = $i }
               for(i = 1; i <= n; i++) for(j = i + 1; j <= n; j++) if(p[j] < p[i]) { t = p[i]; p[i] = p[j]; p[j] = t }
               for(i = 1; i <= n; i++) k = k " " p[i]; print k; delete p }'; }
if [ "${1:-}" = "--list" ]; then lines; exit 0; fi
[ -e "${OCA_DATA}/etc/oca_supervise.off" ] && exit 0
# the gate: cron's DRTRADE_GATE, else osa_prod's (a manager started by oca_ha.sh may not have the crontab variable)
GATE=${DRTRADE_GATE:-${HOME}/git/osa_prod/automate/drtrade_node_gate.sh}
[ -x "${GATE}" ] || GATE=true
"${GATE}" oca_supervise.sh || exit 0
say() { printf '%s %s\n' "$(date '+%F %T')" "$*" >> "${LOG}"; }
run() {                 # $1 the action (ensure, start, stop), the rest the wrapper line
    local act=$1; shift
    local argv
    read -r -a argv <<< "$*"
    case "${argv[0]}" in oca_*_manager.sh) ;; *) say "skipped (not an oca manager wrapper): ${argv[*]}"; return ;; esac
    local out rc
    out=$(timeout 120 "${HERE}/${argv[0]}" "${argv[@]:1}" "${act}" 2>&1 < /dev/null); rc=$?
    if [ -n "${out}" ] || [ ${rc} -ne 0 ] || [ "${act}" != ensure ]; then
        say "${argv[*]} ${act}: rc ${rc} $(printf '%s' "${out}" | tr '\n' ' ')"
    fi
}
mapfile -t NOW < <(lines)
declare -A WANT=() WAS=()
for l in "${NOW[@]}"; do WANT["$(printf '%s\n' "${l}" | key)"]=${l}; done
FIRST=1
if [ -r "${SEEN}" ]; then
    FIRST=0
    while IFS= read -r l; do [ -n "${l}" ] && WAS["$(printf '%s\n' "${l}" | key)"]=${l}; done < "${SEEN}"
fi
# taken out: stop (never when the list has no manager line at all)
if [ ${FIRST} -eq 0 ]; then
    n_want=0; for k in "${!WANT[@]}"; do case "${k}" in oca_*_manager.sh*) n_want=$((n_want + 1)) ;; esac; done
    for k in "${!WAS[@]}"; do
        [ -n "${WANT[${k}]+x}" ] && continue
        if [ ${n_want} -eq 0 ]; then say "the list ${LIST} has no manager line: nothing stopped (${WAS[${k}]} stays)"; continue; fi
        say "taken out of ${LIST}: ${WAS[${k}]}"
        run stop "${WAS[${k}]}"
    done
fi
for l in "${NOW[@]}"; do
    k=$(printf '%s\n' "${l}" | key)
    if [ ${FIRST} -eq 0 ] && [ -z "${WAS[${k}]+x}" ]; then say "new in ${LIST}: ${l}"; run start "${l}"
    else run ensure "${l}"; fi
done
if [ ${#NOW[@]} -gt 0 ]; then
    mkdir -p "$(dirname "${SEEN}")" && printf '%s\n' "${NOW[@]}" > "${SEEN}.tmp" && mv -f "${SEEN}.tmp" "${SEEN}"
fi
exit 0
