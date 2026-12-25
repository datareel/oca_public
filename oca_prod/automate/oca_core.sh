#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_core.sh - add, take out or bring back an OCA core with no restart (owner 12/23/2026: "For OCA we should be able to
# add, change, or remove a core without a restart"). It edits the live managers list, $OCA_DATA/etc/oca_managers.list
# (made from automate/oca_managers.list the first time); the production CIP manager's supervisor (automate/oca_supervise.sh,
# once a minute) then starts a new line's managers and stops a line taken out, with nothing else restarted.
#
#   automate/oca_core.sh list                                  every core: registry, its list lines, its managers
#   automate/oca_core.sh add NAME [--base B] [--owner O] [--hold] [--apply] [--now]
#        a new core: `oca_cores init NAME` (registry + core.json with the defaults, virtual only) when it is not in the
#        registry yet, then its CIP manager and its virtual trader manager (--hold: its TAM and FAM hold managers too)
#        in the list. A core taken out before comes back with the lines it had.
#   automate/oca_core.sh remove NAME [--apply] [--now]
#        take the core's managers out of the list (each line kept as "#off YYYY-MM-DD: ..."): they stop after their
#        running job. Its data, registry entry and settings stay (add brings it back). The production core is refused.
#
# Changing a core needs none of this: its settings (core.json, etc/*.json, trade_settings*.json) are read by every run.
# Dry run unless --apply (prints the list as it would be); --now runs the supervisor at once instead of within a minute.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh"
LIVE=${OCA_DATA}/etc/oca_managers.list
TEMPLATE=${HERE}/oca_managers.list
CORES=${OCA_BIN}/oca_cores
usage() { sed -n '6,21p' "$0" | sed 's/^# \{0,1\}//'; exit 64; }
CMD=${1:-}; shift || true
NAME=""; BASE=""; OWNER=""; HOLD=0; APPLY=0; NOW=0
while [ $# -gt 0 ]; do
    case "$1" in
        --base) BASE=${2:-}; shift 2 ;;
        --owner) OWNER=${2:-}; shift 2 ;;
        --hold) HOLD=1; shift ;;
        --apply) APPLY=1; shift ;;
        --now) NOW=1; shift ;;
        --*) usage ;;
        *) [ -z "${NAME}" ] || usage; NAME=$1; shift ;;
    esac
done
SRC=${LIVE}; [ -e "${LIVE}" ] || SRC=${TEMPLATE}
active_of() {           # the active lines of core $1 in the list
    sed -E -e 's/#.*//' -e 's/[[:space:]]+$//' "${SRC}" | grep -E "^oca_[a-z_]+_manager\.sh .*--core $1( |$)"
}
case "${CMD}" in
    list)
        "${CORES}" list | while read -r n role; do
            if [ "${role}" = production ]; then echo "${n}  production (the main root; its managers: the CIP manager's cron line + the lines without --core)"; continue; fi
            act=$(active_of "${n}" | wc -l); off=$(grep -cE "^#off[^:]*: oca_[a-z_]+_manager\.sh .*--core ${n}( |$)" "${SRC}")
            echo "${n}  dev: ${act} manager line(s) on, ${off} taken out"
            active_of "${n}" | while read -r -a a; do echo "    $("${HERE}/${a[0]}" "${a[@]:1}" status 2>&1 | head -1)"; done
        done
        echo "list: ${SRC}"
        exit 0 ;;
    add|remove) ;;
    *) usage ;;
esac
[ -n "${NAME}" ] || usage
case "${NAME}" in *[!A-Za-z0-9_-]*) echo "ERROR - bad core name: ${NAME}" >&2; exit 64 ;; esac
PROD=$("${CORES}" list | awk '$2 == "production" { print $1 }')
[ "${NAME}" = "${PROD}" ] && { echo "ERROR - ${NAME} is the production core: its managers are not changed here" >&2; exit 64; }
NEW=$(mktemp) || exit 1
trap 'rm -f "${NEW}"' EXIT
cp "${SRC}" "${NEW}"
DAY=$(date +%F)
INIT=0
if [ "${CMD}" = add ]; then
    "${CORES}" list | awk '{ print $1 }' | grep -qx "${NAME}" || INIT=1
    if grep -qE "^#off[^:]*: oca_[a-z_]+_manager\.sh .*--core ${NAME}( |$)" "${NEW}"; then
        # brought back: the lines it had
        sed -i -E "s/^#off[^:]*: (oca_[a-z_]+_manager\.sh .*--core ${NAME}( .*)?)$/\1/" "${NEW}"
    fi
    want=("oca_cip_manager.sh --core ${NAME}" "oca_trader_manager.sh --core ${NAME} --api coinbase --mode virtual")
    [ ${HOLD} -eq 1 ] && want+=("oca_hold_manager.sh --core ${NAME} --model tam" "oca_hold_manager.sh --core ${NAME} --model fam")
    added=0
    for w in "${want[@]}"; do
        if ! sed -E -e 's/#.*//' -e 's/[[:space:]]+/ /g' -e 's/ $//' "${NEW}" | grep -qxF "${w}"; then
            [ ${added} -eq 0 ] && printf '# %s added %s (automate/oca_core.sh add)\n' "${NAME}" "${DAY}" >> "${NEW}"
            echo "${w}" >> "${NEW}"; added=1
        fi
    done
else
    [ -n "$(active_of "${NAME}")" ] || { echo "core ${NAME}: no manager line on in ${SRC}; nothing to take out"; exit 0; }
    sed -i -E "s/^(oca_[a-z_]+_manager\.sh .*--core ${NAME}( .*)?)$/#off ${DAY}: \1/" "${NEW}"
fi
echo "--- ${SRC}"
diff -u "${SRC}" "${NEW}" | tail -n +3
if [ ${APPLY} -eq 0 ]; then
    [ ${INIT} -eq 1 ] && echo "would run: oca_cores init ${NAME}${BASE:+ --base ${BASE}}${OWNER:+ --owner ${OWNER}}"
    echo "DRY RUN - run with --apply to write ${LIVE}"
    exit 0
fi
if [ ${INIT} -eq 1 ]; then
    a=(init "${NAME}"); [ -n "${BASE}" ] && a+=(--base "${BASE}"); [ -n "${OWNER}" ] && a+=(--owner "${OWNER}")
    "${CORES}" "${a[@]}" || { echo "ERROR - oca_cores init ${NAME} failed; the list is unchanged" >&2; exit 1; }
fi
[ -e "${LIVE}" ] && cp -p "${LIVE}" "${LIVE}.bak"
cp "${NEW}" "${LIVE}.tmp" && mv -f "${LIVE}.tmp" "${LIVE}" || { echo "ERROR - could not write ${LIVE}" >&2; exit 1; }
echo "wrote ${LIVE} (the supervisor follows it within a minute)"
if [ ${NOW} -eq 1 ]; then "${HERE}/oca_supervise.sh"; tail -n 8 "${OCA_DATA}/logs/oca_supervise.log" 2>/dev/null; fi
exit 0
