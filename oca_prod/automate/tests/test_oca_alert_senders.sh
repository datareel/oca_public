#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# test_oca_alert_senders.sh: oca_alert_mail.sh (email, SMS) and oca_alert.sh (every channel) with a stand-in msmtp
# and push sender in a scratch folder: nothing is sent. Checks the headers, the subject's CR/LF stripped (no header
# injection), the 140 character plain text, SMS off without OCA_ALERT_SMS, OSA's address as the fallback, "not
# configured" without an address, and oca_alert.sh's exit codes (0 one channel sent, 1 none sent, 2 none configured).
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d) || exit 1
trap 'rm -rf "${T}"' EXIT
FAIL=0
ok() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; FAIL=1; fi; }
printf '#!/bin/sh\necho "account $2 to $3" > "%s/msmtp.$$"\ncat >> "%s/msmtp.$$"\nexit ${FAKE_MSMTP_RC:-0}\n' "${T}" "${T}" > "${T}/msmtp"
printf '#!/bin/sh\ncat > "%s/push.txt"\nexit ${FAKE_PUSH_RC:-0}\n' "${T}" > "${T}/push"
chmod +x "${T}/msmtp" "${T}/push"
export OCA_MSMTP="${T}/msmtp" OCA_ALERT_ENV="${T}/oca.env" OSA_ALERT_ENV="${T}/osa.env"
last() { cat "$(ls -t "${T}"/msmtp.* | head -1)"; }

echo 'OCA_ALERT_EMAIL=me@example.com' > "${T}/oca.env"
printf 'body line\n' | "${HERE}/oca_alert_mail.sh" $'Sub\r\nBcc: x@example.com'; RC=$?
ok "email sent (rc 0)" '[ ${RC} -eq 0 ]'
ok "account osa, to the address" 'last | grep -q "^account osa to me@example.com$"'
ok "CR/LF in the subject cannot add a header" '! last | grep -q "^Bcc:" && last | grep -q "^Subject: Sub  Bcc: x@example.com$"'
ok "body kept" 'last | grep -q "^body line$"'
printf 'x\n' | "${HERE}/oca_alert_mail.sh" --sms 2>/dev/null; RC=$?
ok "SMS off without OCA_ALERT_SMS (rc 2)" '[ ${RC} -eq 2 ]'
printf 'OCA_ALERT_EMAIL=me@example.com\nOCA_ALERT_SMS=5550001111@sms.example.com\nOCA_ALERT_MSMTP_ACCOUNT=oca\n' > "${T}/oca.env"
printf '%0200d\n' 0 | "${HERE}/oca_alert_mail.sh" --sms; RC=$?
ok "SMS sent with its own account (rc 0)" '[ ${RC} -eq 0 ] && last | grep -q "^account oca to 5550001111@sms.example.com$"'
ok "SMS text cut to 140" '[ "$(last | tail -1 | tr -d "\n" | wc -c)" -eq 140 ]'
rm -f "${T}/oca.env"; echo 'OSA_ALERT_EMAIL=osa@example.com' > "${T}/osa.env"
printf 'b\n' | "${HERE}/oca_alert_mail.sh" "s"; RC=$?
ok "no OCA address: OSA's address" '[ ${RC} -eq 0 ] && last | grep -q "to osa@example.com$"'
rm -f "${T}/osa.env"
printf 'b\n' | "${HERE}/oca_alert_mail.sh" "s" 2>/dev/null; RC=$?
ok "no address at all: not configured (rc 2)" '[ ${RC} -eq 2 ]'

export OCA_ALERT_PUSH_CMD="${T}/push"
echo 'OCA_ALERT_EMAIL=me@example.com' > "${T}/oca.env"
printf 'first line\nsecond\n' | "${HERE}/oca_alert.sh" "OCA subject"; RC=$?
ok "oca_alert.sh: mail + push sent, SMS off (rc 0)" '[ ${RC} -eq 0 ] && grep -q "^OCA subject: first line$" "${T}/push.txt"'
FAKE_MSMTP_RC=1 FAKE_PUSH_RC=1 bash -c "printf 'b\n' | '${HERE}/oca_alert.sh' s 2>/dev/null"; RC=$?
ok "oca_alert.sh: every channel failed (rc 1)" '[ ${RC} -eq 1 ]'
rm -f "${T}/oca.env"; printf '#!/bin/sh\nexit 2\n' > "${T}/push"
printf 'b\n' | "${HERE}/oca_alert.sh" s 2>/dev/null; RC=$?
ok "oca_alert.sh: nothing configured (rc 2)" '[ ${RC} -eq 2 ]'
[ ${FAIL} -eq 0 ] && echo PASS || echo FAILED
exit ${FAIL}
