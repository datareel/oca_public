#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_cutover.sh: switch the OCA site from open_crypto to oca_prod (claude_code_docs OCA_PROD_INSTALL_20261119.md).
# DRY RUN unless --apply. In order:
#   1. a copy of the crontab, and of open_crypto's "# >>> OCA crontab" block, into <root>/etc/
#   2. open_crypto's OCA block out of the crontab (every other line kept: OSA, oca_public, OCA_PROD)
#   3. open_crypto's site banner file copied into <root>/all_crypto (when oca_prod has none yet)
#   4. OCA_UPLOAD=1 in <root>/etc/oca.env; website/public.updaters and internal.updaters = oca_prod
#   5. the five oca_prod managers restarted (they load the newest code: archive job, banner)
# The next CIP, TAM, FAM, trader and check runs upload. Live trading stays read-only.
# Undo: automate/oca_cutover.sh --undo --apply (puts the saved block back, uploads off, flags back to open_crypto).
#
#   OCA_DATA=<root> automate/oca_cutover.sh [--apply] [--undo]
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
APPLY=0 UNDO=0
for a in "$@"; do case "$a" in --apply) APPLY=1 ;; --undo) UNDO=1 ;; *) echo "unknown option $a"; exit 64 ;; esac; done
[ -n "${OCA_DATA:-}" ] && [ -d "${OCA_DATA}" ] || { echo "ERROR - set OCA_DATA to the oca_prod data root"; exit 64; }
R=${OCA_DATA}
say() { if [ ${APPLY} -eq 1 ]; then echo "$*"; else echo "DRY RUN: $*"; fi; }
START='^# >>> OCA crontab' END='^# <<< OCA crontab'
STAMP=$(date +%Y%m%d_%H%M%S)
set_flags() {   # $1 = the repo name for both site flags
    for f in public internal; do
        say "website/${f}.updaters = $1"
        [ ${APPLY} -eq 1 ] && printf '# who updates the %s site (oca_cutover.sh %s)\n%s\n' "${f}" "${STAMP}" "$1" > "${R}/website/${f}.updaters"
    done
}
if [ ${UNDO} -eq 1 ]; then
    SAVED=$(ls -t "${R}"/etc/open_crypto_oca_block_*.txt 2>/dev/null | head -1)
    [ -n "${SAVED}" ] || { echo "ERROR - no saved open_crypto block in ${R}/etc"; exit 1; }
    set_flags open_crypto
    say "OCA_UPLOAD=0 in ${R}/etc/oca.env"
    [ ${APPLY} -eq 1 ] && sed -i 's/^OCA_UPLOAD=.*/OCA_UPLOAD=0/' "${R}/etc/oca.env"
    say "put the open_crypto block back from ${SAVED}"
    if [ ${APPLY} -eq 1 ]; then
        CUR=$(crontab -l 2>/dev/null)       # read whole first: the install never races the read
        { printf '%s\n' "${CUR}" | sed "/${START}/,/${END}/d"; cat "${SAVED}"; } | crontab -
    fi
    [ ${APPLY} -eq 0 ] && echo "Nothing changed. Run again with --apply."
    exit 0
fi
CUR=$(crontab -l 2>/dev/null)
N=$(printf '%s\n' "${CUR}" | sed -n "/${START}/,/${END}/p" | wc -l)
say "save the crontab to ${R}/etc/crontab_before_cutover_${STAMP}.txt; open_crypto block (${N} lines) to ${R}/etc/open_crypto_oca_block_${STAMP}.txt"
say "remove open_crypto's OCA block from the crontab"
if [ ${APPLY} -eq 1 ]; then
    printf '%s\n' "${CUR}" > "${R}/etc/crontab_before_cutover_${STAMP}.txt"
    printf '%s\n' "${CUR}" | sed -n "/${START}/,/${END}/p" > "${R}/etc/open_crypto_oca_block_${STAMP}.txt"
    [ "${N}" -gt 0 ] && printf '%s\n' "${CUR}" | sed "/${START}/,/${END}/d" | crontab -
fi
OB="${HOME}/oca_data/all_crypto/oca_banner.json"
if [ -f "${OB}" ] && [ ! -f "${R}/all_crypto/oca_banner.json" ]; then
    say "copy ${OB} to ${R}/all_crypto/"
    [ ${APPLY} -eq 1 ] && mkdir -p "${R}/all_crypto" && cp -p "${OB}" "${R}/all_crypto/"
fi
say "OCA_UPLOAD=1 in ${R}/etc/oca.env"
if [ ${APPLY} -eq 1 ]; then
    touch "${R}/etc/oca.env"
    if grep -q '^OCA_UPLOAD=' "${R}/etc/oca.env"; then sed -i 's/^OCA_UPLOAD=.*/OCA_UPLOAD=1/' "${R}/etc/oca.env"; else echo 'OCA_UPLOAD=1' >> "${R}/etc/oca.env"; fi
fi
set_flags oca_prod
say "restart the five oca_prod managers"
[ ${APPLY} -eq 1 ] && OCA_DATA="${R}" "${HERE}/oca_restart_managers.sh" --apply
if [ ${APPLY} -eq 1 ]; then
    echo "Switched. open_crypto jobs already running finish on their own; check: OCA_DATA=${R} ${HERE}/../cpp/bin/oca_ops check"
else
    echo "Nothing changed. Run again with --apply."
fi
