#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_set_trade_key.sh: put the Coinbase TRADE key (View + Trade, never Transfer) into the encrypted secrets database,
# record coinbase/trade (EPDB group coinbase-trade: COINBASE_TRADE_API_KEY = field username, COINBASE_TRADE_API_SECRET
# = field notes), then check it with Coinbase. Run it on the workstation (it needs the database's master key).
# DRY RUN unless --apply. The key is typed (pasted) at hidden prompts: it never goes on a command line, into a file,
# the shell history or a log.
#
#   automate/oca_set_trade_key.sh [--apply]
#
# Paste the two values the Coinbase Developer Platform showed when the key was made:
#   key name     organizations/<org id>/apiKeys/<key id>   (or the key id alone, for an Ed25519 key)
#   private key  -----BEGIN EC PRIVATE KEY----- ... -----END EC PRIVATE KEY-----   (or one line of base64 for Ed25519)
set -u
# Trading keys (12/10/2026 safeguards): stored in the encrypted secrets database only, never a plain file. Make the
# key on the Coinbase Developer Platform with View and Trade only: transfers and withdrawals OFF.
TRADE_KEYS_ACCEPTED=1
if [ "${TRADE_KEYS_ACCEPTED}" != "1" ]; then
    echo "ERROR - trading keys are not accepted by this source of OCA: it does research and virtual trading only"
    exit 1
fi
HERE=$(cd "$(dirname "$0")" && pwd)
APPLY=0
[ "${1:-}" = "--apply" ] && APPLY=1
CONF=${DRSECRETS_DIR:-${HOME}/.drsecrets}/drsecrets.conf
[ -f "${CONF}" ] || { echo "ERROR - no ${CONF}: the secrets database is not set up here"; exit 1; }
# shellcheck disable=SC1090
. "${CONF}"
[ "${DRSECRETS_KEY_SOURCE:-master}" = "master" ] && [ -n "${DRSECRETS_MASTER_KEY:-}" ] || { echo "ERROR - writing needs the master key (DRSECRETS_KEY_SOURCE=master): run it on the workstation"; exit 1; }
TOOL=${EPDB_AUTH_TOOL:-$(command -v epdb_auth_tool 2>/dev/null || echo /usr/bin/epdb_auth_tool)}   # EPDB 2026.108 RPM: /usr/bin
DB=${DRSECRETS_DB:-${DRSECRETS_DIR:-${HOME}/.drsecrets}/drtrade_secrets.ehd}
[ -x "${TOOL}" ] && [ -f "${DB}" ] || { echo "ERROR - epdb_auth_tool or the database is missing (${TOOL}, ${DB})"; exit 1; }

esc() { local v=${1//\\/\\\\}; v=${v//$'\t'/\\t}; printf '%s' "${v//$'\n'/\\n}"; }
echo "The trade key should be View + Trade only, with transfers and withdrawals OFF (Coinbase Developer Platform)."
echo "It goes into the encrypted secrets database only. It is used only when the live switch is up"
echo "(oca_trader live-switch preview|live --confirm ...); live orders are real money."
read -rs -p "Coinbase key name (not shown): " NAME; echo
NAME=$(printf '%s' "${NAME}" | tr -d '[:space:]')
read -rs -p "Coinbase private key, first line (not shown; a PEM key: keep pasting until its END line): " LINE; echo
SECRET=${LINE}
if [[ "${LINE}" == -----BEGIN* ]]; then
    while [[ "${LINE}" != -----END* ]]; do read -rs LINE || break; SECRET+=$'\n'"${LINE}"; done
fi
[ -n "${NAME}" ] && [ -n "${SECRET}" ] || { echo "ERROR - nothing typed: nothing changed"; exit 1; }
DATA="username=$(esc "${NAME}")"$'\n'"notes=$(esc "${SECRET}")"$'\n'
DRY=--dry-run; [ ${APPLY} -eq 1 ] && DRY=
if ! printf '%s' "${DATA}" | "${TOOL}" --key="${DRSECRETS_MASTER_KEY}" --non-interactive ${DRY} --update-record=coinbase/trade --record-fd=0 "${DB}" > /dev/null 2>&1; then
    printf '%s' "title=coinbase/trade"$'\n'"${DATA}" | "${TOOL}" --key="${DRSECRETS_MASTER_KEY}" --non-interactive ${DRY} --add-record=coinbase/trade --record-fd=0 "${DB}" > /dev/null 2>&1 \
        || { echo "ERROR - epdb_auth_tool could not write coinbase/trade"; exit 1; }
fi
unset NAME SECRET LINE DATA
if [ ${APPLY} -eq 0 ]; then
    echo "DRY RUN - the database accepted the record (nothing written). Run again with --apply."
    exit 0
fi
echo "coinbase/trade written. Checking it with Coinbase (read-only):"
"${HERE}/drsecrets.sh" check coinbase-trade
"${HERE}/oca_live_check.sh" check
echo "The line above must say: key View + Trade, no Transfer."
