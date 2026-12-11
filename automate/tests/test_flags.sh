#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# test_flags.sh: the bash flag gates match python's (oca_common/flags.py) on a scratch main root.
REPO=$(cd "$(dirname "$0")/../.." && pwd)
bad=0
ok() { echo "ok   $1"; }
no() { echo "FAIL $1"; bad=1; }
. "${REPO}/automate/oca_data_flags.sh"
oca_data_gate t download >/dev/null && ok no_flag_download || no no_flag_download
mkdir -p "${OCA_DATA}/flags/writers" "${OCA_DATA}/website"
echo "# who" > "${OCA_DATA}/flags/primary_download"; echo "oca_prod" >> "${OCA_DATA}/flags/primary_download"
echo "oca_prod open_crypto" > "${OCA_DATA}/flags/writers/screeners"
echo "oca_prod oca_public" > "${OCA_DATA}/website/internal.updaters"
echo "oca_prod" > "${OCA_DATA}/website/public.updaters"
oca_data_gate t download >/dev/null && no download_refused || ok download_refused
oca_data_gate t write screeners >/dev/null && no write_refused || ok write_refused
oca_data_gate t write trading >/dev/null && ok write_no_flag || no write_no_flag
grep -q "oca_public t download skipped" "${OCA_DATA}/flags/data_updates.log" && ok logged || no logged
oca_site_gate internal && ok internal_site || no internal_site
oca_site_gate public && no public_site || ok public_site
out=$("${REPO}/automate/oca_upload.sh" public "${OCA_DATA}/flags" x); echo "${out}" | grep -q "skipped: website/public" && ok upload_gate || no upload_gate
grep -q " skipped" "${OCA_DATA}/website/updates.log" && ok site_logged || no site_logged
py=$(python3 -c 'from oca_common import flags; print(flags.may_download(), flags.may_write("screeners"), flags.site_ok("internal"))')
[ "${py}" = "False False True" ] && ok python_agrees || no "python_agrees (${py})"
command rm -rf "${OCA_DATA}/flags" "${OCA_DATA}/website"
exit ${bad}
