#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_banner.sh: the OCA site's news and maintenance banners (cpp/bin/oca_banner on $OCA_DATA/all_crypto/oca_banner.json,
# open_crypto's banner tool and file format), then the upload of the file to the site's all_crypto folder when a change
# was made (automate/oca_upload.sh: only with OCA_UPLOAD=1 and website/public.updaters naming oca_prod).
#
#   automate/oca_banner.sh maintenance "2026-11-21 02:00" "2026-11-21 04:00" "Patching: data updates pause" [--notice-hours 72] [--link URL]
#   automate/oca_banner.sh news "Validation pages are live" [--from START] [--until END] [--link URL]
#   automate/oca_banner.sh list | remove ID | clear
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh"
. "${HERE}/oca_data_flags.sh"
FILE="${OCAall_crypto:-${OCA_DATA}/all_crypto}/oca_banner.json"
"${OCA_BIN}/oca_banner" --file "${FILE}" "$@" || exit $?
case "${1:-}" in
    maintenance|news|remove|clear) ;;
    *) exit 0 ;;              # list: nothing changed
esac
. "${HERE}/oca_upload.sh"
oca_site_upload public "${FILE}" all_crypto || {
    echo "ERROR - upload failed: the site still shows the previous banners. Run the same command again."
    exit 1
}
