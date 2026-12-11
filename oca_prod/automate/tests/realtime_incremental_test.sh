#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# realtime_incremental_test.sh: oca_feed realtime's incremental products scan (performance review 12/04) writes the
# same realtime feed as a full scan of the products file. A products day file is fed in N growing pieces to two scratch
# roots: one full every run (OCA_FEED_FULL=1), one incremental; after every run the two feed files must be byte equal.
# Then the incremental root's scan state is damaged / the feed file removed, and it must fall back to a full scan.
#
#   automate/tests/realtime_incremental_test.sh PRODUCTS.jsonl [PIECES (12)] [ROOT_TO_COPY]
#
# ROOT_TO_COPY (optional) gives trading/ and var/*manager*/history.jsonl so trader and service events are mixed in.
# Writes only under a mktemp folder. Exit 0 = equal.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
BIN=${OCA_TEST_BIN:-${HERE}/../../cpp/bin}
FULLBIN=${OCA_TEST_FULL_BIN:-${BIN}}       # the reference: e.g. the master build's cpp/bin (the code before the scan)
SRC=${1:?products file}; N=${2:-12}; COPY=${3:-}
T=$(mktemp -d) || exit 1
trap 'rm -rf "${T}"' EXIT
DAY=$(head -1 "${SRC}" | grep -o '"timestamp_utc": "[0-9-]*' | cut -d'"' -f4)
NOW=$(TZ=America/New_York date -d "${DAY} 23:58:00" +%s)
for R in full inc; do
    mkdir -p "${T}/${R}/var/oca_market/products" "${T}/${R}/trading"
    if [ -n "${COPY}" ]; then
        cp -r "${COPY}/trading/." "${T}/${R}/trading/" 2>/dev/null
        (cd "${COPY}/var" && find . -path '*manager*' -name history.jsonl -print0 | xargs -0 -I{} cp --parents {} "${T}/${R}/var/") 2>/dev/null
    fi
done
TOTAL=$(wc -l < "${SRC}"); STEP=$(( (TOTAL + N - 1) / N )); FAIL=0
run() { local B=${BIN}; [ "$1" = full ] && B=${FULLBIN}
       OCA_DATA="${T}/$1" OCA_FEED_NOW=${NOW} OCA_FEED_FULL=$2 "${B}/oca_feed" realtime --core test >/dev/null 2>"${T}/$1.err" || { echo "FAIL oca_feed $1: $(cat "${T}/$1.err")"; FAIL=1; }; }
F="var/oca_db/realtime/${DAY}.jsonl"
for ((i = 0; i < N; i++)); do
    for R in full inc; do sed -n "$((i * STEP + 1)),$(((i + 1) * STEP))p" "${SRC}" >> "${T}/${R}/var/oca_market/products/${DAY}.jsonl"; done
    run full 1; run inc 0
    cmp -s "${T}/full/${F}" "${T}/inc/${F}" || { echo "FAIL piece $((i + 1)): the feed files differ"; FAIL=1; break; }
done
[ ${FAIL} -eq 0 ] && echo "PASS ${N} pieces of ${TOTAL} lines: incremental = full ($(wc -l < "${T}/inc/${F}") feed lines)"
# the fallbacks: a damaged state, a removed feed file (both must equal a full scan of a fresh root)
echo '{not json' > "${T}/inc/var/oca_db/realtime/.${DAY}.products_scan.json"; run inc 0
cmp -s "${T}/full/${F}" "${T}/inc/${F}" && echo "PASS damaged state: full scan" || { echo "FAIL damaged state"; FAIL=1; }
rm -f "${T}/inc/${F}" "${T}/full/${F}"; run inc 0; run full 1
cmp -s "${T}/full/${F}" "${T}/inc/${F}" && echo "PASS removed feed file: full scan" || { echo "FAIL removed feed file"; FAIL=1; }
exit ${FAIL}
