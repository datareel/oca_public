#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_alert_mail.sh - send one OCA alert email: the body from stdin, to OCA_ALERT_EMAIL (osa_prod's osa_alert_mail.sh
# twin).
#   echo body | oca_alert_mail.sh "subject"
#   echo text | oca_alert_mail.sh --sms         a short text to OCA_ALERT_SMS (a carrier email-to-text address):
#                                               plain ASCII, at most 140 characters, subject "OCA"
# Config: ~/.config/oca/alerts.env (OCA_ALERT_EMAIL=..., OCA_ALERT_SMS=..., OCA_ALERT_MSMTP_ACCOUNT=...). Without
# OCA_ALERT_EMAIL it uses OSA's address (OSA_ALERT_EMAIL in ~/.config/osa/alerts.env), and without
# OCA_ALERT_MSMTP_ACCOUNT the workstation's alert mail account "osa" in ~/.msmtprc (its password comes from the EPDB
# through msmtp's passwordeval at send time, never from a file). SMS only when OCA_ALERT_SMS is set.
# Exit codes: 0 sent, 1 not sent (reason on stderr), 2 alerts not configured (no address or no msmtp).

ENVF=${OCA_ALERT_ENV:-${HOME}/.config/oca/alerts.env}
if [ -f "${ENVF}" ]; then
    source "${ENVF}"
fi
if [ -z "${OCA_ALERT_EMAIL}" ] && [ -f "${OSA_ALERT_ENV:-${HOME}/.config/osa/alerts.env}" ]; then
    OCA_ALERT_EMAIL=$(source "${OSA_ALERT_ENV:-${HOME}/.config/osa/alerts.env}" > /dev/null 2>&1; printf '%s' "${OSA_ALERT_EMAIL}")
fi
MSMTP=${OCA_MSMTP:-msmtp}
ACCOUNT=${OCA_ALERT_MSMTP_ACCOUNT:-osa}
if [ -z "${OCA_ALERT_EMAIL}" ] || ! command -v "${MSMTP}" > /dev/null 2>&1; then
    echo "oca_alert_mail: not configured (OCA_ALERT_EMAIL / msmtp)" >&2
    exit 2
fi
TO=${OCA_ALERT_EMAIL}
if [ "$1" == "--sms" ]; then
    if [ -z "${OCA_ALERT_SMS}" ]; then
        echo "oca_alert_mail: no OCA_ALERT_SMS (text alerts off)" >&2
        exit 2
    fi
    TO=${OCA_ALERT_SMS}
    BODY=$(tr -cd '\11\12\15\40-\176' | tr '\n\t' '  ' | tr -s ' ' | cut -c1-140)
    {
        echo "To: ${TO}"
        echo "From: ${OCA_ALERT_EMAIL}"
        echo "Subject: OCA"
        echo "Date: $(date -R)"
        echo "Content-Type: text/plain; charset=US-ASCII"
        echo
        echo "${BODY}"
    } | timeout 60 "${MSMTP}" -a "${ACCOUNT}" "${TO}"
    RC=$?
    [ ${RC} -eq 0 ] || { echo "oca_alert_mail: msmtp exit ${RC} (text)" >&2; exit 1; }
    exit 0
fi
# one header line: a CR or LF in the subject would start a new header (Bcc: ...), so they become spaces and the other
# control characters go (osa_prod security review S6)
SUBJECT=$(printf '%s' "$1" | tr '\r\n' '  ' | tr -d '\000-\010\013-\037\177')
[ -n "${SUBJECT//[[:space:]]/}" ] || SUBJECT="OCA alert"
{
    echo "To: ${TO}"
    echo "From: OCA $(hostname -s) <${OCA_ALERT_EMAIL}>"
    echo "Subject: ${SUBJECT}"
    echo "Date: $(date -R)"
    echo "Content-Type: text/plain; charset=UTF-8"
    echo
    cat
} | timeout 60 "${MSMTP}" -a "${ACCOUNT}" "${TO}"
RC=$?
if [ ${RC} -ne 0 ]; then
    echo "oca_alert_mail: msmtp exit ${RC}" >&2
    exit 1
fi
exit 0
