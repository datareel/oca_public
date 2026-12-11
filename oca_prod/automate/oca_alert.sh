#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_alert.sh - one OCA alert on every configured channel: the email (subject + the whole body), the short text
# (SMS, when OCA_ALERT_SMS is set) and the phone push (Pushover), the way osa_prod's managers send theirs.
#   echo body | oca_alert.sh [--no-sms] "subject"      --no-sms: email and push only (the hourly report)
# The short text and the push carry "subject: first body line". Senders: automate/oca_alert_mail.sh and
# oca_alert_push.sh (OCA_ALERT_MAIL_CMD / OCA_ALERT_PUSH_CMD name others, for tests). Each gets 120 s.
# Exit codes: 0 at least one channel sent, 1 none sent, 2 no channel configured.
HERE=$(cd "$(dirname "$0")" && pwd)
MAIL=${OCA_ALERT_MAIL_CMD:-${HERE}/oca_alert_mail.sh}
PUSH=${OCA_ALERT_PUSH_CMD:-${HERE}/oca_alert_push.sh}
NOSMS=0
[ "${1:-}" = "--no-sms" ] && { NOSMS=1; shift; }
SUBJECT=${1:-OCA alert}
BODY=$(cat)
SHORT="${SUBJECT}: $(printf '%s\n' "${BODY}" | head -1)"
SENT=0; FAILED=0
for ch in mail sms push; do
    case ${ch} in
        mail) printf '%s\n' "${BODY}" | timeout 120 "${MAIL}" "${SUBJECT}" ;;
        sms)  [ ${NOSMS} -eq 1 ] && continue
              printf '%s\n' "${SHORT}" | timeout 120 "${MAIL}" --sms ;;
        push) printf '%s\n' "${SHORT}" | timeout 120 "${PUSH}" ;;
    esac
    case $? in 0) SENT=$((SENT + 1)) ;; 2) ;; *) FAILED=$((FAILED + 1)) ;; esac
done
[ ${SENT} -gt 0 ] && exit 0
[ ${FAILED} -gt 0 ] && exit 1
exit 2
