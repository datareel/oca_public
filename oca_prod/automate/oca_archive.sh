#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_archive.sh - keeps the run history of the models smaller, and the job logs in check (open_crypto's oca_archive.sh
# for oca_prod's layout). DRY RUN by default; --apply does it (the cip manager's daily 01:10 `archive` job).
#
#   1. gzip -9 the plain files (.csv .html .txt .json) of the run history folders once their run stamp (the
#      YYYYmmdd_HHMMSS in the file name) is older than OCA_ARCHIVE_GZIP_DAYS (7). Nothing there is deleted.
#      Folders: $OCAscreeners/*/reports/archive/history, $OCAscreeners/cip/watchlists/archive/history,
#      $OCAscreeners/cip/validation/archive/history (the models move older runs there; the uploads exclude archive/)
#   2. delete the job logs older than OCA_LOG_KEEP_DAYS (14): the per-day ones (<job>_<YYYYmmdd>.log, oca_run.sh since
#      12/05, and the managers' oca_*_manager_<job>_<YYYYmmdd>.log) and the older per-run ones (<job>_<YYYYmmdd>_<HHMMSS>.log). $OCAlogs is temporary data, never backed up.
#   3. (performance review 12/04) pack the per-run job logs of each day older than OCA_LOG_PACK_DAYS (2) into one
#      $OCAlogs/archive/jobs_<YYYYmmdd>.tar.gz (~11,000 small files a day on the production root, each taking a
#      whole 4 KB block, ~5x their size on disk); a pack older than OCA_LOG_KEEP_DAYS is deleted like the logs.
#      Read one back: tar -xzOf jobs_<day>.tar.gz --wildcards 'trader_cycle_<day>_09*' | less. 0 = no packing.
#   4. (performance review 12/04) gzip the market snapshot days $OCAvar/oca_market/products/<day>.jsonl and
#      futures/<day>.jsonl (~100 MB + 19 MB a day, each core) older than OCA_MARKET_GZIP_DAYS (3) to <day>.jsonl.gz.
#      The jobs read only today's and yesterday's (market_import, the feeds, the cockpit); a hand re-import of an
#      older day needs `gunzip -k` first. 0 = no compressing.
#   5. (review P4, personal 12/05) delete the gzipped market snapshot days older than OCA_MARKET_KEEP_DAYS (90). 0 = keep
#      them all. Candles, books and trades are not touched.
#
#   automate/oca_archive.sh [--apply]
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh"
APPLY=0
case "${1:-}" in
    --apply) APPLY=1 ;;
    "") ;;
    -h|--help) sed -n '6,19p' "$0"; exit 0 ;;
    *) echo "ERROR - unknown option: $1 (use --apply, or nothing for a dry run)"; exit 64 ;;
esac
DAYS=${OCA_ARCHIVE_GZIP_DAYS:-7}
KEEP=${OCA_LOG_KEEP_DAYS:-14}
PACK=${OCA_LOG_PACK_DAYS:-2}
MKT=${OCA_MARKET_GZIP_DAYS:-3}
MKEEP=${OCA_MARKET_KEEP_DAYS:-90}
for _n in "${DAYS}" "${KEEP}" "${PACK}" "${MKT}" "${MKEEP}"; do
    [[ "${_n}" =~ ^[0-9]+$ ]] || { echo "ERROR - OCA_ARCHIVE_GZIP_DAYS / OCA_LOG_KEEP_DAYS / OCA_LOG_PACK_DAYS / OCA_MARKET_GZIP_DAYS take whole days"; exit 64; }
done
CUTOFF=$(date -d "-${DAYS} days" +%Y%m%d)
SCR=${OCAscreeners:-${OCA_DATA}/screeners}
LOGS=${OCAlogs:-${OCA_DATA}/logs}
COUNT=0 BYTES=0 FAILED=0
for DIR in "${SCR}"/*/reports/archive/history "${SCR}"/cip/watchlists/archive/history "${SCR}"/cip/validation/archive/history; do
    [ -d "${DIR}" ] || continue
    while IFS= read -r -d '' FILE; do
        STAMP=$(basename "${FILE}" | grep -o '_[0-9]\{8\}_[0-9]\{6\}\.' | head -1 | cut -c2-9)
        [ -n "${STAMP}" ] && [ "${STAMP}" -lt "${CUTOFF}" ] || continue
        COUNT=$((COUNT + 1)); BYTES=$((BYTES + $(stat -c %s "${FILE}")))
        if [ ${APPLY} -eq 1 ]; then gzip -9 -f "${FILE}" || FAILED=$((FAILED + 1)); elif [ ${COUNT} -le 10 ]; then echo "would compress ${FILE}"; fi
    done < <(find "${DIR}" -maxdepth 1 -type f \( -name '*.csv' -o -name '*.html' -o -name '*.txt' -o -name '*.json' \) -print0)
done
NLOG=0
if [ -d "${LOGS}" ]; then
    while IFS= read -r -d '' FILE; do
        NLOG=$((NLOG + 1))
        if [ ${APPLY} -eq 1 ]; then rm -f -- "${FILE}"; elif [ ${NLOG} -le 5 ]; then echo "would delete ${FILE}"; fi
    done < <(find "${LOGS}" -maxdepth 1 -type f -mtime +"${KEEP}" \( -name '*_[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9]_[0-9][0-9][0-9][0-9][0-9][0-9].log' -o -name '*_[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9].log' \) -print0)
    [ -d "${LOGS}/archive" ] && while IFS= read -r -d '' FILE; do
        NLOG=$((NLOG + 1))
        if [ ${APPLY} -eq 1 ]; then rm -f -- "${FILE}"; elif [ ${NLOG} -le 5 ]; then echo "would delete ${FILE}"; fi
    done < <(find "${LOGS}/archive" -maxdepth 1 -type f -mtime +"${KEEP}" -name 'jobs_[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9].tar.gz' -print0)
fi
# 3. pack each older day's per-run job logs into one tar.gz (only files whose name carries that day's stamp; a pack is
#    written to a temp name, checked, renamed, and only then are the packed files removed; an existing pack is added to)
NPACK=0 PFILES=0 PFAILED=0
if [ "${PACK}" -gt 0 ] && [ -d "${LOGS}" ]; then
    PCUT=$(date -d "-${PACK} days" +%Y%m%d)
    while IFS= read -r D; do
        [ -n "${D}" ] && [ "${D}" -lt "${PCUT}" ] || continue
        mapfile -d '' -t FILES < <(cd "${LOGS}" && find . -maxdepth 1 -type f -name "*_${D}_[0-9][0-9][0-9][0-9][0-9][0-9].log" -printf '%f\0')
        [ ${#FILES[@]} -gt 0 ] || continue
        NPACK=$((NPACK + 1)); PFILES=$((PFILES + ${#FILES[@]}))
        if [ ${APPLY} -ne 1 ]; then [ ${NPACK} -le 5 ] && echo "would pack ${#FILES[@]} job log(s) of ${D} into ${LOGS}/archive/jobs_${D}.tar.gz"; continue; fi
        mkdir -p "${LOGS}/archive"
        OUT="${LOGS}/archive/jobs_${D}.tar.gz" TMP="${LOGS}/archive/.jobs_${D}.tar.gz.tmp"
        LIST="${LOGS}/archive/.jobs_${D}.list"
        printf '%s\0' "${FILES[@]}" > "${LIST}"
        if [ -f "${OUT}" ]; then
            # add to an existing pack: its files and the new ones into a new pack
            T2=$(mktemp -d "${LOGS}/archive/.repack.XXXXXX")
            ( set -eo pipefail; tar -xzf "${OUT}" -C "${T2}"; cd "${LOGS}"; tar --null -T "${LIST}" -cf - | tar -xf - -C "${T2}"
              cd "${T2}"; find . -maxdepth 1 -type f -printf '%f\0' | LC_ALL=C sort -z | tar --null -T - -czf "${TMP}" )
            PRC=$?; rm -rf "${T2}"
        else
            ( set -o pipefail; cd "${LOGS}" && LC_ALL=C sort -z "${LIST}" | tar --null -T - -czf "${TMP}" ); PRC=$?
        fi
        if [ ${PRC} -eq 0 ] && tar -tzf "${TMP}" >/dev/null 2>&1 && mv -f "${TMP}" "${OUT}"; then
            ( cd "${LOGS}" && xargs -0 rm -f -- < "${LIST}" )
        else
            PFAILED=$((PFAILED + 1)); rm -f "${TMP}"
        fi
        rm -f "${LIST}"
    done < <(find "${LOGS}" -maxdepth 1 -type f -name '*_[0-9][0-9][0-9][0-9][0-9][0-9][0-9][0-9]_[0-9][0-9][0-9][0-9][0-9][0-9].log' -printf '%f\n' \
             | grep -o '_[0-9]\{8\}_[0-9]\{6\}\.log$' | cut -c2-9 | LC_ALL=C sort -u)
fi
# 4. the market snapshot days older than OCA_MARKET_GZIP_DAYS: gzip (a failed gzip leaves the plain file)
NMKT=0 MBYTES=0 MFAILED=0
VAR=${OCAvar:-${OCA_DATA}/var}
if [ "${MKT}" -gt 0 ]; then
    MCUT=$(date -d "-${MKT} days" +%Y-%m-%d)
    for DIR in "${VAR}/oca_market/products" "${VAR}/oca_market/futures"; do
        [ -d "${DIR}" ] || continue
        while IFS= read -r -d '' FILE; do
            D=$(basename "${FILE}" .jsonl)
            [[ "${D}" < "${MCUT}" ]] || continue
            NMKT=$((NMKT + 1)); MBYTES=$((MBYTES + $(stat -c %s "${FILE}")))
            if [ ${APPLY} -eq 1 ]; then nice -n 15 gzip -6 -f "${FILE}" || MFAILED=$((MFAILED + 1)); elif [ ${NMKT} -le 5 ]; then echo "would gzip ${FILE}"; fi
        done < <(find "${DIR}" -maxdepth 1 -type f -name '[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9].jsonl' -print0)
    done
fi
# 5. the gzipped market snapshot days older than OCA_MARKET_KEEP_DAYS (by the day in the name)
NMDEL=0
if [ "${MKEEP}" -gt 0 ]; then
    KCUT=$(date -d "-${MKEEP} days" +%Y-%m-%d)
    for DIR in "${VAR}/oca_market/products" "${VAR}/oca_market/futures"; do
        [ -d "${DIR}" ] || continue
        while IFS= read -r -d '' FILE; do
            D=$(basename "${FILE}" .jsonl.gz)
            [[ "${D}" < "${KCUT}" ]] || continue
            NMDEL=$((NMDEL + 1))
            if [ ${APPLY} -eq 1 ]; then rm -f -- "${FILE}"; elif [ ${NMDEL} -le 5 ]; then echo "would delete ${FILE}"; fi
        done < <(find "${DIR}" -maxdepth 1 -type f -name '[0-9][0-9][0-9][0-9]-[0-9][0-9]-[0-9][0-9].jsonl.gz' -print0)
    done
fi
if [ ${APPLY} -eq 1 ]; then
    echo "compressed ${COUNT} history file(s), $((BYTES / 1048576)) MB before; ${FAILED} failed; deleted ${NLOG} job log(s) older than ${KEEP} days"
    echo "packed ${PFILES} job log(s) of ${NPACK} day(s); ${PFAILED} failed; gzipped ${NMKT} market day file(s), $((MBYTES / 1048576)) MB before; ${MFAILED} failed; deleted ${NMDEL} market day file(s) older than ${MKEEP} days"
else
    echo "DRY RUN - would compress ${COUNT} history file(s) ($((BYTES / 1048576)) MB) and delete ${NLOG} job log(s) older than ${KEEP} days. Run with --apply to do it."
    echo "DRY RUN - would pack ${PFILES} job log(s) of ${NPACK} day(s), gzip ${NMKT} market day file(s) ($((MBYTES / 1048576)) MB) and delete ${NMDEL} older than ${MKEEP} days"
fi
[ ${FAILED} -eq 0 ] && [ ${PFAILED} -eq 0 ] && [ ${MFAILED} -eq 0 ]
