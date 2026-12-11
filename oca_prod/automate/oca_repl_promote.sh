#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_repl_promote.sh - the OCA takeover step on the standby: the replicated day stores become the node's own.
# DRY RUN unless --apply.
#
#   automate/oca_repl_promote.sh [--apply] [--hub DIR] [--data DIR] [--wait SECS]
#        --hub   the copy hub's folder (default $OCA_OBJREPL_HUB, set_vars.sh: NAME/oodb/YYYY/MM/DD, oca_repl_hub.status)
#        --data  the OCA data root the managers read (default $OCA_DATA, set_vars.sh)
#
# oca_repl_hub copy (cpp/oca_ops/oca_repl_hub.cpp) fills <hub>/NAME/oodb, while the managers read
# <data>/db/NAME/oodb, and the DRCM rsync no longer copies oodb/ (oca_sync_list.sh). At a takeover, before the OCA
# managers start (osa_oca_crontab.sh start), this:
#   1. stops the copy hub: the pid in <hub>/oca_repl_hub.status, only when /proc shows it is `oca_repl_hub copy`
#      (never a pattern match), TERM, then waits for it; then holds <hub>/hub.lock (the cron line's flock) so cron
#      cannot start it again while the days move. The failover crontab must not carry the copy line.
#   2. for every database in <data>/flags/replicate (db/NAME lines), every replicated day: a day whose export
#      (oca_repl_hub export) equals the node's own is left; any other day is copied in (a hidden stage folder,
#      then one rename), the node's old day moved to <data>/db/NAME/oodb_promote_backup/<stamp>/YYYY/MM/DD (kept),
#      then checked: its export must be the copy's, else the old day is put back.
#      A database whose writer.lock is held is refused (nothing may write while its days move).
#   3. writes <hub>/PROMOTED (when, by whom): the copy hub's days are now this node's.
# Exit 0 = every day promoted or already equal (or would be), 1 = a day refused or failed, 2 = usage, 3 = the
# copy hub would not stop.
#
# Running as primary from here (AWS sending back to the workstation) is the later failover design; until then the
# workstation's days are rebuilt from AWS's exports (automate/oca_db_rebuild.sh) when it comes back.

set -u
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "${HERE}/.." && pwd)
. "${REPO}/bash/env/set_vars.sh"
HUBBIN=${OCA_BIN}/oca_repl_hub
HUB=${OCA_OBJREPL_HUB}
DATA=${OCA_DATA}
APPLY=0
WAIT=30
while [ $# -gt 0 ]; do
    case "$1" in
        --apply) APPLY=1 ;;
        --hub) HUB=$2; shift ;;
        --data) DATA=$2; shift ;;
        --wait) WAIT=$2; shift ;;
        *) echo "usage: oca_repl_promote.sh [--apply] [--hub DIR] [--data DIR] [--wait SECS]"; exit 2 ;;
    esac
    shift
done
case "${WAIT}" in ''|*[!0-9]*) echo "oca_repl_promote: --wait takes seconds"; exit 2 ;; esac
[ -x "${HUBBIN}" ] || { echo "oca_repl_promote: ${HUBBIN} is not built"; exit 2; }
[ -d "${HUB}" ] || { echo "oca_repl_promote: no copy hub folder ${HUB}"; exit 2; }
[ -f "${DATA}/flags/replicate" ] || { echo "oca_repl_promote: no ${DATA}/flags/replicate"; exit 2; }
STAMP=$(date +%Y%m%d_%H%M%S)
say() { echo "$(date '+%Y-%m-%d %H:%M:%S') oca_repl_promote: $*"; }
[ ${APPLY} -eq 1 ] || say "DRY RUN (nothing changes): add --apply"

# ---- 1. the copy hub stops and stays stopped ----
PID=$(awk '$1=="pid"{print $2}' "${HUB}/oca_repl_hub.status" 2>/dev/null)
# the process must be `oca_repl_hub copy`: its first argument's base name and its second argument, exactly
is_copy_hub() {
    [ -r "/proc/$1/cmdline" ] || return 1
    local a0 a1
    { IFS= read -r -d '' a0 && IFS= read -r -d '' a1; } < "/proc/$1/cmdline" || return 1
    [ "${a0##*/}" = "oca_repl_hub" ] && [ "${a1}" = "copy" ]
}
if [ -n "${PID}" ] && is_copy_hub "${PID}"; then
    if [ ${APPLY} -eq 0 ]; then
        say "would stop the copy hub (pid ${PID})"
    else
        say "stopping the copy hub (pid ${PID})"
        kill -TERM "${PID}" 2>/dev/null
        for _ in $(seq 1 "${WAIT}"); do [ -d /proc/${PID} ] || break; sleep 1; done
        # 11/29/2026 (OSA's twin): a copy hub that ignores TERM gets KILL, then 30 s more, instead of leaving OCA off
        if [ -d /proc/${PID} ] && is_copy_hub "${PID}"; then
            say "the copy hub (pid ${PID}) did not stop in ${WAIT} s after TERM: KILL"
            kill -KILL "${PID}" 2>/dev/null
            for _ in $(seq 1 30); do [ -d /proc/${PID} ] || break; sleep 1; done
        fi
        if [ -d /proc/${PID} ]; then say "the copy hub (pid ${PID}) did not stop: nothing promoted"; exit 3; fi
    fi
else
    say "the copy hub is not running"
fi
if [ ${APPLY} -eq 1 ]; then
    exec 9>>"${HUB}/hub.lock"
    flock -w "${WAIT}" 9 || { say "${HUB}/hub.lock is still held (a copy hub is running): nothing promoted"; exit 3; }
fi

# ---- 2. the days ----
RC=0
N_SAME=0; N_MOVED=0
while read -r line; do
    case "${line}" in db/*) NAME=${line#db/} ;; *) continue ;; esac
    NAME=${NAME%%/*}
    SRC="${HUB}/${NAME}/oodb"
    DST="${DATA}/db/${NAME}/oodb"
    [ -d "${SRC}" ] || { say "${NAME}: nothing replicated"; continue; }
    if [ ${APPLY} -eq 1 ]; then
        mkdir -p "${DATA}/db/${NAME}"
        exec 8>>"${DATA}/db/${NAME}/writer.lock"
        if ! flock -n 8; then say "${NAME}: a writer holds writer.lock: refused"; RC=1; exec 8>&-; continue; fi
    fi
    for D in "${SRC}"/[0-9][0-9][0-9][0-9]/[0-9][0-9]/[0-9][0-9]; do
        [ -f "${D}/objects.gxd" ] || continue
        R=${D#"${SRC}"/}
        DAY=${R:0:4}-${R:5:2}-${R:8:2}
        A=$("${HUBBIN}" export "${NAME}" "${DAY}" --into "${HUB}" 2>/dev/null | sha256sum | cut -c1-16)
        if [ -d "${DST}/${R}" ]; then
            B=$(OCA_DATA="${DATA}" "${HUBBIN}" export "${NAME}" "${DAY}" --data "${DATA}" 2>/dev/null | sha256sum | cut -c1-16)
            if [ "${A}" = "${B}" ]; then N_SAME=$((N_SAME + 1)); continue; fi
        fi
        if [ ${APPLY} -eq 0 ]; then
            say "${NAME} ${DAY}: would copy the replicated day in$([ -d "${DST}/${R}" ] && echo ' (the node'"'"'s day differs: kept in oodb_promote_backup)')"
            N_MOVED=$((N_MOVED + 1))
            continue
        fi
        PARENT="${DST}/${R%/*}"
        TMP="${PARENT}/.${R##*/}.promote.$$"
        BACK="${DATA}/db/${NAME}/oodb_promote_backup/${STAMP}/${R}"
        mkdir -p "${PARENT}"
        rm -rf "${TMP}"
        if ! cp -a "${D}" "${TMP}"; then say "${NAME} ${DAY}: copy failed"; rm -rf "${TMP}"; RC=1; continue; fi
        if [ -d "${DST}/${R}" ]; then
            mkdir -p "${BACK%/*}" && mv "${DST}/${R}" "${BACK}" || { say "${NAME} ${DAY}: old day not moved"; rm -rf "${TMP}"; RC=1; continue; }
        fi
        mv "${TMP}" "${DST}/${R}"
        B=$(OCA_DATA="${DATA}" "${HUBBIN}" export "${NAME}" "${DAY}" --data "${DATA}" 2>/dev/null | sha256sum | cut -c1-16)
        if [ "${A}" != "${B}" ]; then
            say "${NAME} ${DAY}: the promoted day does not export as the copy: old day put back"
            rm -rf "${DST:?}/${R}"
            [ -d "${BACK}" ] && mv "${BACK}" "${DST}/${R}"
            RC=1
            continue
        fi
        say "${NAME} ${DAY}: promoted$([ -d "${BACK}" ] && echo " (old day in ${BACK#"${DATA}"/})")"
        N_MOVED=$((N_MOVED + 1))
    done
    [ ${APPLY} -eq 1 ] && exec 8>&-
done < "${DATA}/flags/replicate"

# ---- 3. the mark ----
if [ ${APPLY} -eq 1 ] && [ ${RC} -eq 0 ]; then
    printf 'promoted %s by %s on %s: %d days copied in, %d already equal\n' "$(date -Is)" "$(id -un)" "$(hostname -s)" \
        "${N_MOVED}" "${N_SAME}" > "${HUB}/PROMOTED"
fi
say "${N_MOVED} day(s) $([ ${APPLY} -eq 1 ] && echo promoted || echo 'would be promoted'), ${N_SAME} already equal, exit ${RC}"
exit ${RC}
