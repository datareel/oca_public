#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_manager_env.sh: sourced by the oca_*_manager.sh wrappers. Takes --core NAME off the arguments (the rest go to
# the manager in ARGS), points the environment at that core's root and refuses the main root.
CORE=${OCA_CORE:-}
ARGS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --core) CORE=$2; shift 2 ;;
        *) ARGS+=("$1"); shift ;;
    esac
done
. "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/../bash/env/set_vars.sh"
PY=${OCA_MANAGER_PYTHON:-${OCA_PYTHON:-python3}}
PRODROOT=$("${PY}" -c 'from oca_cores import registry as r; print(r.main_data_dir())')
if [ ! -d "${PRODROOT}" ]; then    # never create a production root: a missing one is a wrong OCA_PROD_DATA / OCA_DATA
    echo "refusing: the production data root ${PRODROOT} does not exist (OCA_PROD_DATA / OCA_DATA)"
    return 64
fi
if [ -n "${CORE}" ]; then
    ENVLINES=$("${PY}" -m oca_cores.registry env "${CORE}") || return 1
    eval "${ENVLINES}"
    export OCA_CORE="${CORE}"
    ARGS+=(--core "${CORE}")
fi
MAIN=$("${PY}" -c 'from oca_cores import registry as r; print(r.main_data_dir())')
if [ "${OCA_DATA}" = "${MAIN}" ] && [ "${OCA_ALLOW_MAIN:-0}" != "1" ]; then
    echo "refusing: the managers would run on the main data root ${MAIN} (the production oca_prod's); use --core dev"
    return 64
fi
