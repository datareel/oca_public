#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# test_oca_hourly_report.sh: cpp/bin/oca_hourly_report on a scratch root with a stand-in sender (nothing is sent):
# the push line (first body line) has today's P/L, the open / closed trades, the validation and the confidence; the
# email has the trades, the grouped refusals, the validation table and the score bands; the sender is called with
# --no-sms; no status file = zeros and a note, never a crash.
#   automate/tests/test_oca_hourly_report.sh [BIN_DIR]
set -u
HERE=$(cd "$(dirname "$0")/../.." && pwd)
B=${1:-${HERE}/cpp/bin}
T=$(mktemp -d) || exit 1
trap 'rm -rf "${T}"' EXIT
N=$(TZ=America/New_York date -d '2026-11-23 12:01' +%s)
mkdir -p "${T}/screeners/cip/trader" "${T}/v" "${T}/trading/coinbase/virtual"
echo '{"mode":"virtual","day":"2026-11-23","kill":"clear","cash":2871.55,"start_cash":49134.13,"held":{"VVV-USD":[83.497,24.8631]},"day_pnl":-8.3,"fees":8.3}' > "${T}/st.json"
echo '{"trades":7,"wins":1,"closed":6,"net":-866.7,"fees":199.24}' > "${T}/screeners/cip/trader/cip_trader.json"
printf 'Day,Product,Entry,Exit_Mode,Result,Net,Net_Pct,Fees,Cost,Avg_Buy,Avg_Sell,Exits\n2026-11-22,SKY-USD,scale_in,target1,Win,12.5,0.01,2,1000,1,1,target\n2026-11-23,VVV-USD,scale_in,ladder,Open,-0.83,-0.0004,8.3,2075.99,24.86,,\n' > "${T}/screeners/cip/trader/cip_trader_trades.csv"
printf 'Day,Trades,Wins,Win_Rate,Net,Fees,Cumulative,Note\n2026-11-23,1,0,,-0.83,8.3,-866.70,\n' > "${T}/screeners/cip/trader/cip_trader_days.csv"
printf '{"time":"x","event":"placed"}\n{"time":"x","event":"refused","reason":"day trade score 29 under 30"}\n{"time":"x","event":"refused","reason":"day trade score 28 under 30"}\n' > "${T}/trading/coinbase/virtual/2026-11-23.jsonl"
printf 'DT_Rank,Product,Day_Trade_Score,Collapse_Risk,Outcome,Net_Dollars,Exit_Reason,Entered\n1,DRV-USD,46.0,Low,Target 1,25.0,"hit, sold",True\n2,QNT-USD,33.0,High,No entry,0.0,never dipped,False\n' > "${T}/v/cip_validation_2026-11-23.csv"
echo '{"overall":{"picks":24,"taken":3,"wins":0,"net_dollars":-82.57,"expectancy":-0.0463},"confidence":{"score":12,"label":"Very low (provisional)","basis":"b"},"calibration":[{"band":"0-40","picks":13,"taken":2,"wins":0,"net_dollars":-58.32}]}' > "${T}/v/cip_confidence.json"
printf '#!/bin/sh\necho "args $*" > "%s/sent.txt"; cat >> "%s/sent.txt"\n' "${T}" "${T}" > "${T}/sender"; chmod +x "${T}/sender"
export OCA_DATA="${T}" OCAscreeners="${T}/screeners" OCAtrading="${T}/trading" OCA_ALERT_CMD="${T}/sender" OCA_HOME="${T}"
FAIL=0
ok() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; FAIL=1; fi; }
"${B}/oca_hourly_report" --status "${T}/st.json" --validation "${T}/v" --send --now ${N} > /dev/null; RC=$?
ok "sent (rc 0), email and push only" '[ ${RC} -eq 0 ] && head -1 "${T}/sent.txt" | grep -q "^args --no-sms OCA hourly 2026-11-23 12:01 ET: CIP P/L -\$8.30$"'
L2=$(sed -n 2p "${T}/sent.txt")
ok "push line: P/L, trades, total, validation, confidence" '[ "${L2}" = "CIP 11-23 P/L -\$8.30 (fees 8.30), 1 open 0 closed, total -\$866.70 | validation 1 of 2 taken, +\$25.00 | confidence 12 Very low (provisional)" ]'
ok "email: today's trade row" 'grep -q "VVV-USD *Open *-\$0.83" "${T}/sent.txt"'
ok "email: refusals grouped by words" 'grep -q "2x  day trade score N under N" "${T}/sent.txt"'
ok "email: validation row with a quoted reason" 'grep -q "DRV-USD *46.0 *Low *Target 1 *+\$25.00 *hit, sold" "${T}/sent.txt"'
ok "email: score band row" 'grep -q "0-40 *13 *2 *0 *-\$58.32" "${T}/sent.txt"'
echo "another trader run holds the lock: exiting" > "${T}/st.json"
"${B}/oca_hourly_report" --status "${T}/st.json" --validation "${T}/v" --now ${N} > "${T}/print.txt"; RC=$?
ok "unreadable status: printed with a note (rc 0)" '[ ${RC} -eq 0 ] && grep -q "status was not readable" "${T}/print.txt"'
[ ${FAIL} -eq 0 ] && echo PASS || echo FAILED
exit ${FAIL}
