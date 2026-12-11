#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_keys.sh's trade key gate (review 11/21 S7) with a stand-in drsecrets.sh (never the real database) and a temp
# flags folder: the Coinbase trade key stays only for oca_prod on the production core where flags/writers/trading names
# oca_prod; another writer, no flag file, another repo name or a DEV core drops it (an ERROR line, never a value).
set -u
export OCA_KEYS_DB=/nonexistent/oca_keys.ehd   # never the person's own keys store (oca_keys)
HERE=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d); trap 'rm -rf -- "$W"' EXIT
cat > "$W/drs.sh" <<'X'
export CRYPTOPANIC_API_KEY=t1 COINBASE_TRADE_API_KEY=t2 COINBASE_TRADE_API_SECRET=t3
true
X
mkdir -p "$W/d" "$W/flags/writers"; touch "$W/d/drsecrets.conf"
bad=0
run() {      # run FLAGS_DIR CORE UPDATER -> "key|secret|err"
    DRSECRETS_DIR="$W/d" OCA_KEYS_DRSECRETS="$W/drs.sh" OCA_FLAGS_DIR="$1" OCA_CORE="$2" OCA_DATA_UPDATER="$3" bash -c \
        '. "$0" coinbase-trade 2> "'"$W"'/err"; echo "${COINBASE_TRADE_API_KEY:-}|${COINBASE_TRADE_API_SECRET:-}|$(grep -c "ERROR - oca_keys: the Coinbase trade key" "'"$W"'/err")"' \
        "${HERE}/../oca_keys.sh"
}
ck() { if [ "$2" != "$3" ]; then echo "FAIL $1: got '$2' want '$3'"; bad=1; else echo "ok   $1"; fi; }
# the source's trading key rule (1 in the private production source, 0 in the public copy): with 0, nothing keeps it
ACC=$(sed -n 's/^_ock_trade_keys_accepted=\([01]\)$/\1/p' "${HERE}/../oca_keys.sh")
KEPT="t2|t3|0"; [ "${ACC}" = 1 ] || KEPT="||0"
echo "trading keys accepted by this source: ${ACC:-unknown}"
printf '# writers\noca_prod\n' > "$W/flags/writers/trading"
ck "oca_prod is the trading writer: kept (only where the source accepts trading keys)" "$(run "$W/flags" "" "")" "${KEPT}"
ck "a DEV core: dropped (no gate message)" "$(run "$W/flags" dev "")" "||0"
ck "another repo name: dropped" "$(run "$W/flags" "" oca_public)" "$([ "${ACC}" = 1 ] && echo '||1' || echo '||0')"
printf 'oca_public\n' > "$W/flags/writers/trading"
ck "oca_public is the trading writer: dropped" "$(run "$W/flags" "" "")" "$([ "${ACC}" = 1 ] && echo '||1' || echo '||0')"
rm -f "$W/flags/writers/trading"
ck "no flag file: dropped (fail closed)" "$(run "$W/flags" "" "")" "$([ "${ACC}" = 1 ] && echo '||1' || echo '||0')"
printf 'oca_prod oca_public\n' > "$W/flags/writers/trading"
ck "oca_prod among two writers: kept (where accepted)" "$(run "$W/flags" "" "")" "${KEPT}"
# no owner record check (retired 12/10/2026): the same scripts in a tree without OWNER_EXCEPTION_TRADE_KEYS.md keep the
# trade key as the source allows
mkdir -p "$W/oca_prod_norec/automate"; cp "${HERE}/../oca_keys.sh" "${HERE}/../oca_data_flags.sh" "$W/oca_prod_norec/automate/"
printf '# writers\noca_prod\n' > "$W/flags/writers/trading"
ck "no record file needed: kept where accepted" "$(DRSECRETS_DIR="$W/d" OCA_KEYS_DRSECRETS="$W/drs.sh" OCA_FLAGS_DIR="$W/flags" OCA_CORE= OCA_DATA_UPDATER= bash -c \
    '. "$0" coinbase-trade 2>/dev/null; echo "${COINBASE_TRADE_API_KEY:-}|${COINBASE_TRADE_API_SECRET:-}"' "$W/oca_prod_norec/automate/oca_keys.sh")" \
    "$([ "${ACC}" = 1 ] && echo 't2|t3' || echo '|')"
[ "$bad" = 0 ] && echo "run_oca_keys_trade_gate_tests.sh: OK"
exit "$bad"
