#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_db_rebuild.sh - rebuild OCA database days from their text exports (the master copy), e.g. after a format change
# (11/20: DB_VERSION 2, the byte-sortable index key). DRY RUN unless --apply.
#
#   automate/oca_db_rebuild.sh [--apply] [--database NAME] [--day YYYY-MM-DD]     default: every database, every day
#
# For each day with an export: the day's newest export (DD.txt, or the highest DD.vN.txt) is checked, the day folder is
# moved to db/<database>/oodb_rebuild_backup/<stamp>/YYYY/MM/DD (kept, never deleted), the day is imported again by
# cpp/bin/oca_market_db (market) or cpp/bin/oca_db (the rest; each takes writer.lock), then --check'ed and
# exported again: the new export must equal the old one byte for byte, else the old day folder is put back.
# A day with no export is left alone (and reported). Exit 0 = every day rebuilt (or would be), 1 = a problem.

set -u
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "${HERE}/.." && pwd)
BIN=${REPO}/cpp/bin
DATA=${OCA_DATA:-${HOME}/oca_data}
APPLY=0
ONLY_DB=""
ONLY_DAY=""
while [ $# -gt 0 ]; do
    case "$1" in
        --apply) APPLY=1 ;;
        --database) ONLY_DB=$2; shift ;;
        --day) ONLY_DAY=$2; shift ;;
        *) echo "usage: oca_db_rebuild.sh [--apply] [--database NAME] [--day YYYY-MM-DD]"; exit 2 ;;
    esac
    shift
done
STAMP=$(date +%Y%m%d_%H%M%S)
RC=0
[ ${APPLY} -eq 1 ] || echo "DRY RUN (nothing changes): add --apply"

for DBDIR in "${DATA}"/db/*/; do
    DB=$(basename "${DBDIR}")
    [ -d "${DBDIR}oodb" ] || continue
    [ -z "${ONLY_DB}" ] || [ "${ONLY_DB}" = "${DB}" ] || continue
    for DAYDIR in "${DBDIR}"oodb/[0-9][0-9][0-9][0-9]/[0-9][0-9]/[0-9][0-9]; do
        [ -d "${DAYDIR}" ] || continue
        D=${DAYDIR#"${DBDIR}"oodb/}
        DAY=${D:0:4}-${D:5:2}-${D:8:2}
        [ -z "${ONLY_DAY}" ] || [ "${ONLY_DAY}" = "${DAY}" ] || continue
        EXDIR="${DBDIR}export/${D:0:4}/${D:5:2}"
        EX=$(ls -1 "${EXDIR}/${D:8:2}.txt" "${EXDIR}/${D:8:2}".v*.txt 2>/dev/null | sort -V | tail -1)
        if [ -z "${EX}" ]; then
            echo "${DB} ${DAY}: no export: left alone"
            RC=1
            continue
        fi
        if [ ${APPLY} -eq 0 ]; then
            echo "${DB} ${DAY}: would rebuild from ${EX#"${DATA}"/}"
            continue
        fi
        BACK="${DBDIR}oodb_rebuild_backup/${STAMP}/${D}"
        TOOL="${BIN}/oca_db --database ${DB} --root ${DBDIR%/}"
        [ "${DB}" = "market" ] && TOOL="${BIN}/oca_market_db --root ${DBDIR%/}"
        (
            # the import takes the database's writer.lock itself: here only "no writer now" (none is scheduled
            # between the 00:15 import and the next one; the tools refuse a held lock)
            flock -n "${DBDIR}writer.lock" true || { echo "${DB} ${DAY}: a writer holds writer.lock: left alone"; exit 1; }
            mkdir -p "$(dirname "${BACK}")" && mv "${DAYDIR}" "${BACK}" || exit 1
            ${TOOL} --import "${EX}" > /dev/null || { echo "${DB} ${DAY}: import failed: old day put back"; rm -rf "${DAYDIR}"; mv "${BACK}" "${DAYDIR}"; exit 1; }
            CHECK=$(${TOOL} --day "${DAY}" --check 2>&1) || { echo "${DB} ${DAY}: check failed (${CHECK}): old day put back"; rm -rf "${DAYDIR}"; mv "${BACK}" "${DAYDIR}"; exit 1; }
            NEW=$(mktemp)
            # the export of the rebuilt day must be the export it came from, byte for byte
            ${TOOL} --day "${DAY}" --export > /dev/null 2>&1
            NEWEX=$(ls -1 "${EXDIR}/${D:8:2}.txt" "${EXDIR}/${D:8:2}".v*.txt 2>/dev/null | sort -V | tail -1)
            if [ "${NEWEX}" != "${EX}" ]; then
                echo "${DB} ${DAY}: the rebuilt day exports differently (${NEWEX##*/}): old day put back"
                rm -f "${NEWEX}"; rm -rf "${DAYDIR}"; mv "${BACK}" "${DAYDIR}"; rm -f "${NEW}"; exit 1
            fi
            rm -f "${NEW}"
            echo "${DB} ${DAY}: rebuilt from ${EX#"${DATA}"/} (old day kept in ${BACK#"${DATA}"/})"
        ) || RC=1
    done
done
exit ${RC}
