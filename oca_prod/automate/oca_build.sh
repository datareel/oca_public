#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_build.sh: build cpp/ without touching a running program: the programs build into cpp/build-stage/bin (their own
# build tree, cpp/build-stage), then each one that changed is renamed into cpp/bin (an atomic rename: a running manager
# or job keeps its old inode; the next start uses the new one). Load rule: nice 10, idle I/O, -j4.
#
#   automate/oca_build.sh [--dry-run] [TARGET ...]     no target = everything
#
# A running manager starts itself again into its new program at its first quiet moment (12/23/2026, manager.h
# self_update; docs/NO_RESTART.md); every job runs the new programs from its next run. --dry-run builds and lists what would change, renames nothing.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
CPP=$(cd "${HERE}/../cpp" && pwd)
DRY=0
if [ "${1:-}" = "--dry-run" ]; then DRY=1; shift; fi
STAGE="${CPP}/build-stage"
mkdir -p "${STAGE}/bin" "${CPP}/bin"
nice -n 10 cmake -S "${CPP}" -B "${STAGE}" -DOCA_BIN_DIR="${STAGE}/bin" > "${STAGE}/cmake.log" 2>&1 || { echo "ERROR - cmake failed (${STAGE}/cmake.log)"; exit 1; }
if [ $# -gt 0 ]; then T=(); for t in "$@"; do T+=(--target "$t"); done; else T=(); fi
nice -n 10 ionice -c3 cmake --build "${STAGE}" -j4 "${T[@]}" > "${STAGE}/build.log" 2>&1 || { echo "ERROR - build failed: $(grep -m1 'error' "${STAGE}/build.log")"; exit 1; }
N=0
for f in "${STAGE}"/bin/*; do
    [ -f "${f}" ] && [ -x "${f}" ] || continue
    b=$(basename "${f}")
    if cmp -s "${f}" "${CPP}/bin/${b}"; then continue; fi
    N=$((N + 1))
    if [ ${DRY} -eq 1 ]; then echo "would update ${b}"; continue; fi
    cp -p "${f}" "${CPP}/bin/.${b}.new" && mv -f "${CPP}/bin/.${b}.new" "${CPP}/bin/${b}" && echo "updated ${b}"
done
echo "${N} program(s) $([ ${DRY} -eq 1 ] && echo 'would change' || echo 'changed')"
