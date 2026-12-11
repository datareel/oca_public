#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_test_order.sh: ONE small real Coinbase order to prove the live path before the first live day (the owner's OK): a
# LIMIT BUY far under the market (it cannot fill), read back, then cancelled at once (oca_trader test-order). The trade
# key comes from the encrypted secrets database (oca_keys.sh coinbase-trade). DRY RUN unless --apply.
#
#   automate/oca_test_order.sh [--product SOL-USD] [--size 0.1] [--limit 20] [--apply]
#
# Limits in the program: a BUY only, size x limit at most $20, limit at most half the last price, production core only.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
P=SOL-USD SIZE=0.1 LIMIT=20 APPLY=0
while [ $# -gt 0 ]; do
    case "$1" in --product) P=$2; shift 2 ;; --size) SIZE=$2; shift 2 ;; --limit) LIMIT=$2; shift 2 ;; --apply) APPLY=1; shift ;; *) echo "unknown option $1"; exit 64 ;; esac
done
. "${HERE}/../bash/env/set_vars.sh"
if [ ${APPLY} -eq 0 ]; then
    echo "DRY RUN: would place BUY ${SIZE} ${P} at ${LIMIT} on the live Coinbase account, read it back and cancel it."
    echo "Run again with --apply (the owner's OK)."
    exit 0
fi
. "${HERE}/oca_keys.sh" coinbase-trade
OCA_COINBASE_TEST_ORDER=1 exec "${OCA_BIN}/oca_trader" test-order --mode live --product "${P}" --size "${SIZE}" --limit "${LIMIT}"
