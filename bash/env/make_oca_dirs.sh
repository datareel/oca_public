#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# make_oca_dirs.sh: makes the OCA_DATA folders (set_vars.sh names them). Dry run unless --go.
#
#   bash/env/make_oca_dirs.sh          print what would be made
#   bash/env/make_oca_dirs.sh --go     make them (mkdir -p, never removes or changes anything)

. "$(dirname "${BASH_SOURCE[0]}")/set_vars.sh"
GO=0
[ "${1:-}" = "--go" ] && GO=1
for d in "${OCAetc}" "${OCAdb}" "${OCAvar}" "${OCAproc}" "${OCAlogs}" "${OCAcores}" \
         "${OCAscreeners}" "${OCAprofiles}" "${OCAtrading}"; do
    if [ -d "${d}" ]; then
        echo "exists    ${d}"
    elif [ "${GO}" = 1 ]; then
        mkdir -p "${d}" && echo "made      ${d}"
    else
        echo "would make ${d}"
    fi
done
[ "${GO}" = 1 ] || echo "(dry run: add --go to make them)"
