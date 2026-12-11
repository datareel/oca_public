#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# test_oca_alert_watch.sh: cpp/bin/oca_alert_watch on a scratch data root with a stand-in sender (nothing is sent):
# healthy = no alert; a FAIL line = one "not ready" alert; the same area later = no second one; a failed send is
# tried again; recovered = one message; the news writer quiet 50 min, and yesterday's news day not imported after
# 01:00 ET, each alert; a stale process check alerts.
#   automate/tests/test_oca_alert_watch.sh [BIN_DIR]
set -u
HERE=$(cd "$(dirname "$0")/../.." && pwd)
B=${1:-${HERE}/cpp/bin}
T=$(mktemp -d) || exit 1
trap 'rm -rf "${T}"' EXIT
mkdir -p "${T}/proc" "${T}/db/news/oodb/2026/11/22"
printf '#!/bin/sh\n{ echo "== $1"; cat; } >> "%s/sent.txt"\nexit ${SENDER_RC:-0}\n' "${T}" > "${T}/sender"
chmod +x "${T}/sender"
export OCA_DATA="${T}" OCAproc="${T}/proc" OCAdb="${T}/db" OCA_ALERT_CMD="${T}/sender" OCA_HOME="${T}"
FAIL=0
N=$(TZ=America/New_York date -d '2026-11-23 10:00' +%s)
pc() { echo "{\"checks\":[$1]}" > "${T}/proc/oca_process_check.json"; touch -d "@$2" "${T}/proc/oca_process_check.json"; }
step() {   # NAME NOW WANT_RC WANT_SENT
    "${B}/oca_alert_watch" --alert --now "$2" > "${T}/out.txt"; local rc=$? n
    n=$(grep -c '^==' "${T}/sent.txt" 2>/dev/null); n=${n:-0}
    if [ ${rc} -eq "$3" ] && [ "${n}" -eq "$4" ]; then echo "ok   $1"; else echo "FAIL $1 (rc ${rc}, sent ${n})"; cat "${T}/out.txt"; FAIL=1; fi
}
pc '{"level":"PASS","area":"x","text":"ok"}' ${N}; echo ${N} > "${T}/proc/news.last"; touch "${T}/db/news/oodb/2026/11/22/commit.bin"
step "healthy: no alert" ${N} 0 0
pc '{"level":"FAIL","area":"trader","text":"last good run 70 minutes ago"}' ${N}
step "a FAIL line: one not-ready alert" ${N} 1 1
pc '{"level":"FAIL","area":"trader","text":"last good run 85 minutes ago"}' $((N + 900))
step "same area, older: no second alert" $((N + 900)) 1 1
pc '' $((N + 1800))
SENDER_RC=1 "${B}/oca_alert_watch" --alert --now $((N + 1800)) > /dev/null
step "recovered (after one failed send): one message" $((N + 1800)) 0 3
echo $((N - 1200)) > "${T}/proc/news.last"
step "news writer quiet 50 min: news alert" $((N + 1800)) 1 4
echo $((N + 2000)) > "${T}/proc/news.last"
step "news back: recovered" $((N + 2000)) 0 5
N2=$(TZ=America/New_York date -d '2026-11-24 02:00' +%s); echo ${N2} > "${T}/proc/news.last"; pc '' ${N2}
step "yesterday's news day not imported at 02:00: news alert" ${N2} 1 6
step "the process check stale 50 min: not-ready alert (+ news changed)" $((N2 + 3000)) 1 8
[ ${FAIL} -eq 0 ] && echo PASS || echo FAILED
exit ${FAIL}
