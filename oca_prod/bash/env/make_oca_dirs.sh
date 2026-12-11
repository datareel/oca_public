#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# make_oca_dirs.sh - creates the OCA data folders under ${OCA_DATA} (sourced by set_vars.sh; quiet when they exist)

for _d in "${OCAetc}" "${OCAdb}" "${OCAvar}" "${OCAproc}" "${OCAlogs}" "${OCAcores}" \
          "${OCAscreeners}" "${OCAprofiles}" "${OCAtrading}"; do
    [ -n "${_d}" ] && [ ! -d "${_d}" ] && mkdir -p "${_d}"
done
unset _d
