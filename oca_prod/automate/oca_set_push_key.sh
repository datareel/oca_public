#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_set_push_key.sh: put OCA's own Pushover app into the encrypted secrets database, record alerts/pushover_oca
# (field username = the Pushover user key, field password = the OCA application API token), then send one test push
# with it. automate/oca_alert_push.sh uses this record first and OSA's alerts/pushover only when it is missing.
# Run it on the workstation (it needs the database's master key). DRY RUN unless --apply. Both values are typed
# (pasted) at hidden prompts: they never go on a command line, into a file, the shell history or a log.
#
#   automate/oca_set_push_key.sh [--apply]
#
# Running it again replaces the record's two fields (a new token, a new user key). To go back to OSA's app, delete
# the record: epdb_auth_tool --key=<master key file> --delete-record=alerts/pushover_oca <database>.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
REC=alerts/pushover_oca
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

read -rs -p "Pushover user key (not shown): " USERKEY; echo
read -rs -p "OCA application API token (not shown): " TOKEN; echo
USERKEY=$(printf '%s' "${USERKEY}" | tr -d '[:space:]')
TOKEN=$(printf '%s' "${TOKEN}" | tr -d '[:space:]')
[ -n "${USERKEY}" ] && [ -n "${TOKEN}" ] || { echo "ERROR - nothing typed: nothing changed"; exit 1; }
# Pushover keys are 30 letters and digits
[[ "${USERKEY}" =~ ^[A-Za-z0-9]{30}$ ]] && [[ "${TOKEN}" =~ ^[A-Za-z0-9]{30}$ ]] \
    || { echo "ERROR - a Pushover user key and API token are 30 letters and digits each: nothing changed"; exit 1; }
DATA="username=${USERKEY}"$'\n'"password=${TOKEN}"$'\n'
DRY=--dry-run; [ ${APPLY} -eq 1 ] && DRY=
if ! printf '%s' "${DATA}" | "${TOOL}" --key="${DRSECRETS_MASTER_KEY}" --non-interactive ${DRY} --update-record=${REC} --record-fd=0 "${DB}" > /dev/null 2>&1; then
    printf '%s' "title=${REC}"$'\n'"${DATA}" | "${TOOL}" --key="${DRSECRETS_MASTER_KEY}" --non-interactive ${DRY} --add-record=${REC} --record-fd=0 "${DB}" > /dev/null 2>&1 \
        || { echo "ERROR - epdb_auth_tool could not write ${REC}"; exit 1; }
fi
unset USERKEY TOKEN DATA
if [ ${APPLY} -eq 0 ]; then
    echo "DRY RUN - the database accepted the record (nothing written). Run again with --apply."
    exit 0
fi
echo "${REC} written. Sending one test push with it:"
if echo "OCA test push from $(hostname -s): the OCA Pushover app (${REC}) works" | OCA_ALERT_PUSH_PRIORITY=0 "${HERE}/oca_alert_push.sh"; then
    echo "sent: $(tail -1 "${OCA_PUSH_LOG:-${HOME}/.config/oca/push.log}")"
else
    echo "ERROR - the test push was not sent (see above): check the user key and token, then run this again"
    exit 1
fi
