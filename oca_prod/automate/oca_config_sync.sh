#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_config_sync.sh - the manual config sync between the two drtrade nodes for OCA: the files in
# automate/oca_config_sync.manifest that neither the DRCM rsync of ~/oca_data nor the database replication copy
# (~/.config/oca key files, the secrets database, the learned fits in oca_data/var). personal 11/24.
#   oca_config_sync.sh [diff] [--from here|peer|workstation|aws] [--json] [--quiet]
#   oca_config_sync.sh sync [--from ...] [--only GLOB] [--run] [--force]     (dry run without --run)
# The engine is osa_prod's cpp/bin/osa_config_sync (the same tool OSA uses) run with OCA's manifest: only paths,
# sizes, md5s and times are printed or logged, never contents. Every replaced file is backed up first
# (~/backups/config_sync_<time>).

if [ -z "${TZ}" ]; then
    export TZ="America/New_York"
fi
OCA_REPO=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
OSA_PROD=${OSA_PROD_REPO:-${HOME}/git/osa_prod}
TOOL=${OSA_PROD}/cpp/bin/osa_config_sync
if [ ! -x "${TOOL}" ]; then
    echo "oca_config_sync.sh: ${TOOL} not found (build osa_prod, or set OSA_PROD_REPO)" >&2
    exit 1
fi
export OSA_REPO=${OSA_PROD}
exec "${TOOL}" --manifest "${OCA_REPO}/automate/oca_config_sync.manifest" "$@"
