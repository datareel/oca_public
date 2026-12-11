#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_alert_pass.sh - msmtp's passwordeval for the alert mail (OCA's, and OSA's while its own copy lives only in the
# retired open_stock checkout): prints the Gmail app password of the EPDB record "alerts/gmail" (field 3, Password)
# to stdout, for msmtp only. Spaces are removed (Google shows the app password in groups of 4). Nothing else is
# printed; errors go to stderr. The port of open_stock's automate/osa_alert_pass.sh.
# drsecrets.sh is not changed: the "alerts" group lives only in this script's private drsecrets folder
# (~/.config/oca/alert_mail_drsecrets: a drsecrets.map with that one line and a drsecrets.conf that reads the real
# ~/.drsecrets/drsecrets.conf), so no trading job can load it. A `drsecrets.sh lock` (~/.drsecrets/locked) is honored.
# ~/.msmtprc:   passwordeval <oca_prod>/automate/oca_alert_pass.sh
# Exit codes: 0 ok, 1 not found / database error, 3 locked.

OCA_REPO=${OCA_REPO:-$(cd "$(dirname "$0")/.." && pwd)}
REAL=${HOME}/.drsecrets
if [ -f "${REAL}/locked" ]; then
    echo "oca_alert_pass: the secrets database is locked (drsecrets.sh lock)" >&2
    exit 3
fi
PRIV=${HOME}/.config/oca/alert_mail_drsecrets
(umask 077; mkdir -p "${PRIV}") || exit 1
echo 'alerts OCA_ALERT_GMAIL_APP_PASSWORD 3 alerts/gmail' > "${PRIV}/drsecrets.map"
{
    echo "# written by oca_alert_pass.sh: the real settings, the alerts map in this folder"
    echo "[ -f ${REAL}/drsecrets.conf ] && source ${REAL}/drsecrets.conf"
    echo "DRSECRETS_DB=${REAL}/drtrade_secrets.ehd"
} > "${PRIV}/drsecrets.conf"
export DRSECRETS_DIR=${PRIV}
source "${OCA_REPO}/automate/drsecrets.sh" alerts > /dev/null || {
    echo "oca_alert_pass: EPDB record alerts/gmail not loaded" >&2
    exit 1
}
if [ -z "${OCA_ALERT_GMAIL_APP_PASSWORD}" ]; then
    echo "oca_alert_pass: EPDB record alerts/gmail has no Password" >&2
    exit 1
fi
printf '%s\n' "${OCA_ALERT_GMAIL_APP_PASSWORD// /}"
