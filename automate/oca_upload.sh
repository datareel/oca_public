#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_upload.sh - upload a folder to the OCA website, only when website/<site>.updaters names oca_public.
#
#   automate/oca_upload.sh public|internal LOCAL_DIR REMOTE_SUBDIR [--go]
#
# The target is $OCA_UPLOAD_TARGET (user@host:path, set by the owner; nothing is uploaded without it). Dry run (rsync -n)
# unless --go. Each upload is a line in website/updates.log: time, repo, site, source, server folder, result.
# NOTICE: data analysis only, not financial advice.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh"
. "${HERE}/oca_data_flags.sh"
SITE=${1:-}; SRC=${2:-}; DST=${3:-}; GO=${4:-}
[ -n "${SITE}" ] && [ -d "${SRC}" ] && [ -n "${DST}" ] || { sed -n '6,13p' "$0"; exit 64; }
if ! oca_site_gate "${SITE}" "${SRC}" "${DST}"; then
    echo "skipped: website/${SITE}.updaters does not name $(oca_repo_name)"; exit 0
fi
if [ -z "${OCA_UPLOAD_TARGET:-}" ]; then
    echo "skipped: no OCA_UPLOAD_TARGET"; exit 0
fi
DRY=-n; [ "${GO}" = "--go" ] && DRY=
rsync -az ${DRY} "${SRC}/" "${OCA_UPLOAD_TARGET}/${DST}/"; RC=$?
oca_site_log "${SITE}" "${SRC}" "${DST}" "${RC}${DRY:+ dry-run}"
exit ${RC}
