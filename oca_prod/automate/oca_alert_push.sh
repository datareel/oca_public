#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_alert_push.sh - one Pushover notification to the owner's phone: the text from stdin (plain ASCII, first 250
# characters), title "OCA", priority 1 (high: past quiet hours) unless OCA_ALERT_PUSH_PRIORITY is set.
#   echo text | oca_alert_push.sh
# The user key and app token come from the EPDB record alerts/pushover_oca (OCA's own app, oca_set_push_key.sh), else
# alerts/pushover (OSA's shared app) (Username = user key, Password = API token), at send time, loaded in this
# script's own shell from a private drsecrets folder (drsecrets.sh unchanged, no trading job can load them).
# They go only in the HTTPS POST body (curl, from 0600 files), never in argv, a URL or a log.
# Log: ~/.config/oca/push.log (time, HTTP status, Pushover status, which record; never a key).
# Off: OCA_ALERT_PUSH=off in ~/.config/oca/alerts.env. Exit codes: 0 sent, 1 not sent, 2 not configured / off.

ENVF=${OCA_ALERT_ENV:-${HOME}/.config/oca/alerts.env}
if [ -f "${ENVF}" ]; then
    source "${ENVF}"
fi
if [ "${OCA_ALERT_PUSH}" == "off" ]; then
    echo "oca_alert_push: off (OCA_ALERT_PUSH=off)" >&2
    exit 2
fi
if [ -z "${OCA_REPO:-}" ]; then
    OCA_REPO=$(cd "$(dirname "$0")/.." && pwd)
fi
TEXT=$(tr -cd '\11\12\15\40-\176' | tr '\n\t' '  ' | tr -s ' ' | cut -c1-250)
if [ -z "${OCA_PUSHOVER_USER}" ] || [ -z "${OCA_PUSHOVER_TOKEN}" ]; then      # tests set both
    REAL=${HOME}/.drsecrets
    [ -f "${REAL}/locked" ] && { echo "oca_alert_push: the secrets database is locked" >&2; exit 1; }
    PRIV=${HOME}/.config/oca/alert_push_drsecrets
    (umask 077; mkdir -p "${PRIV}") || exit 1
    printf '%s\n' "[ -f ${REAL}/drsecrets.conf ] && source ${REAL}/drsecrets.conf" \
        "DRSECRETS_DB=${REAL}/drtrade_secrets.ehd" > "${PRIV}/drsecrets.conf"
    # OCA's own Pushover app (record alerts/pushover_oca, automate/oca_set_push_key.sh) first, else OSA's shared one
    for REC in alerts/pushover_oca alerts/pushover; do
        printf '%s\n' "alerts OCA_PUSHOVER_USER 2 ${REC}" "alerts OCA_PUSHOVER_TOKEN 3 ${REC}" > "${PRIV}/drsecrets.map"
        DRSECRETS_DIR=${PRIV} source "${OCA_REPO}/automate/drsecrets.sh" alerts 2> /dev/null
        [ -n "${OCA_PUSHOVER_USER}" ] && [ -n "${OCA_PUSHOVER_TOKEN}" ] && break
        unset OCA_PUSHOVER_USER OCA_PUSHOVER_TOKEN
    done
    if [ -z "${OCA_PUSHOVER_USER}" ] || [ -z "${OCA_PUSHOVER_TOKEN}" ]; then
        echo "oca_alert_push: no EPDB record alerts/pushover_oca or alerts/pushover (push alerts not configured)" >&2
        exit 2
    fi
    PUSH_REC=${REC}
fi
export OCA_PUSHOVER_USER OCA_PUSHOVER_TOKEN
# the POST (curl; the token and user key go only in the request body, read from 0600 files in a private temp folder,
# never in argv, a URL or a log)
URL=${OCA_PUSHOVER_URL:-https://api.pushover.net/1/messages.json}
TMPD=$(umask 077; mktemp -d) || exit 1
trap 'rm -rf "${TMPD}"' EXIT
(umask 077; printf '%s' "${OCA_PUSHOVER_TOKEN}" > "${TMPD}/t"; printf '%s' "${OCA_PUSHOVER_USER}" > "${TMPD}/u"
 printf '%s' "${TEXT:-OCA alert}" > "${TMPD}/m")
unset OCA_PUSHOVER_TOKEN OCA_PUSHOVER_USER
CODE=$(curl -sS --max-time 30 -o "${TMPD}/r" -w '%{http_code}' -X POST \
       --data-urlencode "token@${TMPD}/t" --data-urlencode "user@${TMPD}/u" --data-urlencode "title=OCA" \
       --data-urlencode "message@${TMPD}/m" --data-urlencode "priority=${OCA_ALERT_PUSH_PRIORITY:-1}" "${URL}" 2> /dev/null)
[ -z "${CODE}" ] || [ "${CODE}" == "000" ] && CODE="error curl"
STATUS=$(grep -o '"status" *: *[0-9]*' "${TMPD}/r" 2> /dev/null | grep -o '[0-9]*$')
LOG=${OCA_PUSH_LOG:-${HOME}/.config/oca/push.log}
printf '%s http %s status %s record %s\n' "$(date '+%Y-%m-%d %H:%M:%S')" "${CODE}" "${STATUS:--}" "${PUSH_REC:-preset}" >> "${LOG}" 2> /dev/null
if [ "${CODE}" == "200" ] && [ "${STATUS}" == "1" ]; then
    exit 0
fi
echo "oca_alert_push: Pushover http ${CODE} status ${STATUS:--}" >&2
exit 1
