#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_keys.sh with a stand-in drsecrets.sh (never the real database): the groups are passed through, a DEV core
# drops the Coinbase trading key, a missing setup is an ERROR line and no plain-text fallback.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
W=$(mktemp -d); trap 'rm -rf -- "$W"' EXIT
cat > "$W/drs.sh" <<'X'
echo "$@" > "${DRS_ARGS_OUT}"
export CRYPTOPANIC_API_KEY=t1 COINBASE_TRADE_API_KEY=t2 COINBASE_TRADE_API_SECRET=t3
true
X
mkdir -p "$W/d"; touch "$W/d/drsecrets.conf"
bad=0
ck() { if [ "$2" != "$3" ]; then echo "FAIL $1: got '$2' want '$3'"; bad=1; fi; }
out=$(DRSECRETS_DIR="$W/d" OCA_KEYS_DRSECRETS="$W/drs.sh" DRS_ARGS_OUT="$W/args" OCA_CORE=dev bash -c \
      '. "$0" crypto-news bogus coingecko; echo "${CRYPTOPANIC_API_KEY:-}|${COINBASE_TRADE_API_KEY:-}"' "${HERE}/../oca_keys.sh")
ck "dev core" "$out" "t1|"
ck "groups" "$(cat "$W/args")" "crypto-news coingecko"
out=$(DRSECRETS_DIR="$W/d" OCA_KEYS_DRSECRETS="$W/drs.sh" DRS_ARGS_OUT="$W/args" OCA_CORE= bash -c \
      '. "$0" coinbase-trade; echo "${COINBASE_TRADE_API_KEY:-}"' "${HERE}/../oca_keys.sh")
ck "DEV never keeps the trade key, even with OCA_CORE empty" "$out" ""
out=$(DRSECRETS_DIR="$W/none" OCA_KEYS_DRSECRETS="$W/drs.sh" DRS_ARGS_OUT="$W/args" bash -c \
      '. "$0" crypto-news 2>&1; echo "|${CRYPTOPANIC_API_KEY:-}"' "${HERE}/../oca_keys.sh")
case "$out" in "ERROR - oca_keys: no secrets database setup"*"|") ;; *) echo "FAIL no setup: $out"; bad=1 ;; esac
[ "$bad" = 0 ] && echo "test_oca_keys.sh: OK"
exit "$bad"
