#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_prod_install.sh: set up an oca_prod data root and merge the OCA_PROD crontab block (owner runs it; no session
# installs anything). DRY RUN by default: it prints what it would do and changes nothing; --apply does it.
#
#   automate/oca_prod_install.sh --root DIR [--apply]          the root (flag files) + the crontab block
#   automate/oca_prod_install.sh --remove [--apply]            take the OCA_PROD block out of the crontab (data kept)
#
# --root DIR   the data root; while open_crypto's OCA block still writes ~/oca_data, use a separate root (the shadow
#              run). The block's OCA_PROD_DATA line is set to DIR (left commented when DIR is ~/oca_data).
# Root setup: creates DIR, copies the flag templates (data/flags) into DIR/flags and DIR/website only where no file
# exists yet (an existing flag is never overwritten). Crontab: the old OCA_PROD block (between its marker lines) is
# replaced; every other line (open_crypto's OCA block, OSA, oca_public) is kept as it is. A copy of the crontab
# before the change goes to DIR/etc/crontab_before_<stamp>.txt. Nothing is started here: cron's next minute runs the
# managers' `ensure`. Undo: --remove --apply, then stop the managers (automate/oca_*_manager.sh stop).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "${HERE}/.." && pwd)
ROOT="" APPLY=0 REMOVE=0
while [ $# -gt 0 ]; do
    case "$1" in
        --root) ROOT=${2:-}; shift 2 ;;
        --apply) APPLY=1; shift ;;
        --remove) REMOVE=1; shift ;;
        -h|--help) sed -n '6,21p' "$0"; exit 0 ;;
        *) echo "ERROR - unknown argument $1"; exit 64 ;;
    esac
done
say() { if [ ${APPLY} -eq 1 ]; then echo "$*"; else echo "DRY RUN: $*"; fi; }
BLOCK="${REPO}/automate/oca_prod.crontab"
START='^# >>> OCA_PROD crontab' END='^# <<< OCA_PROD crontab'
CURRENT=$(crontab -l 2> /dev/null || true)
KEPT=$(printf '%s\n' "${CURRENT}" | sed "/${START}/,/${END}/d")

if [ ${REMOVE} -eq 1 ]; then
    say "remove the OCA_PROD block from the crontab ($(printf '%s\n' "${CURRENT}" | sed -n "/${START}/,/${END}/p" | wc -l) lines)"
    [ ${APPLY} -eq 1 ] && printf '%s\n' "${KEPT}" | crontab -
    echo "The managers keep running until stopped: automate/oca_cip_manager.sh stop (and the trader, hold, news ones)."
    exit 0
fi

[ -n "${ROOT}" ] || { echo "ERROR - give --root DIR (see --help)"; exit 64; }
case "${ROOT}" in /*) ;; *) echo "ERROR - --root must be a full path"; exit 64 ;; esac
[ -x "${REPO}/cpp/bin/oca_cip_manager" ] || { echo "ERROR - cpp/bin is not built (cmake --build cpp/build -j4)"; exit 1; }

say "data root ${ROOT}"
[ ${APPLY} -eq 1 ] && mkdir -p "${ROOT}/flags/writers" "${ROOT}/website" "${ROOT}/etc"
for f in "${REPO}"/data/flags/writers.*; do
    dest="${ROOT}/flags/writers/${f##*writers.}"
    if [ -e "${dest}" ]; then echo "keep ${dest} (exists)"; else say "copy ${f##*/} -> ${dest}"; [ ${APPLY} -eq 1 ] && cp "${f}" "${dest}"; fi
done
for pair in "primary_download:flags" "public.updaters:website" "internal.updaters:website"; do
    name=${pair%%:*} dest="${ROOT}/${pair##*:}/${pair%%:*}"
    if [ -e "${dest}" ]; then echo "keep ${dest} (exists)"; else say "copy ${name} -> ${dest}"; [ ${APPLY} -eq 1 ] && cp "${REPO}/data/flags/${name}" "${dest}"; fi
done

NEW=$(cat "${BLOCK}")
if [ "${ROOT%/}" != "${HOME}/oca_data" ]; then
    NEW=$(printf '%s\n' "${NEW}" | sed "s|^# OCA_PROD_DATA=/full/path/to/oca_prod_data\$|OCA_PROD_DATA=${ROOT%/}|")
    printf '%s\n' "${NEW}" | grep -q "^OCA_PROD_DATA=${ROOT%/}\$" || { echo "ERROR - the block has no OCA_PROD_DATA line to set"; exit 1; }
fi
if printf '%s\n' "${CURRENT}" | grep -q "${START}"; then say "replace the OCA_PROD block in the crontab"; else say "add the OCA_PROD block to the crontab"; fi
echo "---- the block ----"
printf '%s\n' "${NEW}" | grep -v '^#'
echo "-------------------"
if [ ${APPLY} -eq 1 ]; then
    STAMP=$(date +%Y%m%d_%H%M%S)
    printf '%s\n' "${CURRENT}" > "${ROOT}/etc/crontab_before_${STAMP}.txt"
    { printf '%s\n' "${KEPT}"; printf '%s\n' "${NEW}"; } | crontab -
    echo "crontab updated (before: ${ROOT}/etc/crontab_before_${STAMP}.txt). The managers start within a minute."
    echo "Check: OCA_DATA=${ROOT} ${REPO}/cpp/bin/oca_ops check"
else
    echo "Nothing changed. Run again with --apply to do it."
fi
