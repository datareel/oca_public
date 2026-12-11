#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# The live switch's commands on a scratch data folder, no network, no key (12/10/2026 safeguards): off by default,
# turning it up needs the typed confirm, turning it off never does, halt and kill_all_oca.sh turn it off and trip
# KILL_live, and the real-order paths are refused while it is down.
#   automate/tests/run_oca_live_switch_tests.sh [BIN_DIR]     (default cpp/bin)
set -u
export OCA_KEYS_DB=/nonexistent/oca_keys.ehd   # never the person's own keys store (oca_keys)
HERE=$(cd "$(dirname "$0")" && pwd)
BIN=${1:-${HERE}/../../cpp/bin}
T="${BIN}/oca_trader"
[ -x "$T" ] || { echo "no ${T}: build first"; exit 1; }
W=$(mktemp -d); trap 'rm -rf -- "$W"' EXIT
mkdir -p "$W/trading"
export OCA_DATA="$W" OCA_TRADING_DISABLED=
unset OCA_COINBASE_LIVE COINBASE_TRADE_API_KEY COINBASE_TRADE_API_SECRET
bad=0
ck() { if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2' want '$3'"; bad=1; fi; }
has() { if printf '%s' "$2" | grep -qF -- "$3"; then echo "ok   $1"; else echo "FAIL $1: '$3' not in: $2"; bad=1; fi; }
sw() { "$T" live-switch "$@" --data-dir "$W" 2>&1; }

has "off by default" "$(sw status)" "live switch: off"
out=$(sw live); rc=$?
ck "live without --confirm: refused (rc 2)" "$rc" 2
has "  and it says the confirm and real money" "$out" 'LIVE coinbase'
out=$(sw live --confirm "live coinbase"); rc=$?
ck "a wrong confirm: refused" "$rc" 2
has "still off" "$(sw status)" "live switch: off"
out=$(OCA_COINBASE_TEST_ORDER=1 "$T" test-order --mode live --product BTC-USD --size 0.0001 --limit 1 --data-dir "$W" 2>&1); rc=$?
ck "test-order with the switch off: refused" "$rc" 2
has "  because of the switch" "$out" "live switch is off"
ck "preview with its confirm" "$(sw preview --confirm "PREVIEW coinbase" >/dev/null; echo $?)" 0
has "  status preview" "$(sw status)" "live switch: preview"
out=$(OCA_COINBASE_TEST_ORDER=1 "$T" test-order --mode live --product BTC-USD --size 0.0001 --limit 1 --data-dir "$W" 2>&1)
has "test-order at preview: refused (needs live)" "$out" "needs live"
ck "live with its confirm" "$(sw live --confirm "LIVE coinbase" >/dev/null; echo $?)" 0
has "  status live" "$(sw status)" "live switch: live"
ck "off needs no confirm" "$(sw off >/dev/null; echo $?)" 0
has "  status off" "$(sw status)" "live switch: off"
sw live --confirm "LIVE coinbase" >/dev/null
out=$("$T" halt --data-dir "$W" --reason "test" 2>&1); rc=$?
ck "halt: rc 0, no confirm" "$rc" 0
has "  switch off after halt" "$(sw status)" "live switch: off"
ck "  KILL_live tripped" "$([ -f "$W/trading/KILL_live" ] && echo yes)" yes
rm -f "$W/trading/KILL_live"
sw live --confirm "LIVE coinbase" >/dev/null
OCA_DATA="$W" bash "${HERE}/../kill_all_oca.sh" --reason test >/dev/null 2>&1
has "kill_all_oca.sh turns the switch off" "$(sw status)" "live switch: off"
ck "  and trips KILL_live" "$([ -f "$W/trading/KILL_live" ] && echo yes)" yes
ck "the switch log has every change" "$(wc -l < "$W/trading/live_switch.log" | tr -d " ")" 7
if grep -qiE 'secret|BEGIN|apiKeys' "$W/trading/live_switch.log"; then echo "FAIL the switch log holds key text"; bad=1; else echo "ok   the switch log holds no key text"; fi
[ "$bad" = 0 ] && echo "run_oca_live_switch_tests.sh: OK"
exit "$bad"
