#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_live_check.sh: the READ-ONLY look at the live Coinbase account (cpp/bin/oca_trader check|status --mode live:
# GET requests only, production core only). The trade key comes from the encrypted secrets database (oca_keys.sh
# coinbase-trade); nothing is sent to the exchange.
#
#   automate/oca_live_check.sh [check|status]      check (default): one line; status: the JSON snapshot
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
CMD=${1:-check}
case "${CMD}" in check|status) ;; *) echo "usage: $0 [check|status]"; exit 64 ;; esac
. "${HERE}/../bash/env/set_vars.sh"
. "${HERE}/oca_keys.sh" coinbase-trade
exec "${OCA_BIN}/oca_trader" "${CMD}" --mode live
