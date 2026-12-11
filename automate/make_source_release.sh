#!/bin/bash
# Copyright (c) 2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# make_source_release.sh - the source archives of one oca_public release: oca_public-<version>.tar.gz and .zip made
# with git archive from a commit (only tracked files), each with <file>.sha256, plus SHA256SUMS. Source code only:
# the archives are refused when they hold a binary (license rules 12/09/2026). Runs public_release_check.sh on the
# same commit first. Dry run unless --go (it then lists what it would write). Never tags, pushes or uploads.
#
#   automate/make_source_release.sh [--go] [--ref REF] [--out DIR]
#     --ref   the commit to release (default HEAD); the version is that commit's version.txt
#     --out   where the archives go (default ./release-<version>, refused when it exists)
#   OCA_PUBLISH_NAMES=FILE  the private name list for public_release_check.sh (its default otherwise)
# Exit 0 done (or dry run clean), 1 a check failed, 64 options.
set -u
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
GO=0; REF=HEAD; OUT=""
while [ $# -gt 0 ]; do
    case "$1" in
        --go) GO=1; shift ;;
        --ref) REF=$2; shift 2 ;;
        --out) OUT=$2; shift 2 ;;
        *) echo "usage: $0 [--go] [--ref REF] [--out DIR]" >&2; exit 64 ;;
    esac
done
REV=$(git -C "${HERE}" rev-parse --verify -q "${REF}^{commit}") || { echo "ERROR - no commit ${REF}" >&2; exit 64; }
VER=$(git -C "${HERE}" show "${REV}:version.txt" 2>/dev/null | tr -d '[:space:]')
[[ "${VER}" =~ ^[0-9][0-9A-Za-z.-]*$ ]] || { echo "ERROR - version.txt of ${REF} is not a version ('${VER}')" >&2; exit 1; }
NAME="oca_public-${VER}"
OUT=${OUT:-${PWD}/release-${VER}}

"${HERE}/automate/public_release_check.sh" ${OCA_PUBLISH_NAMES:+--names "${OCA_PUBLISH_NAMES}"} --ref "${REV}" || { echo "ERROR - public_release_check found something in ${REF}" >&2; exit 1; }

W=$(mktemp -d "${TMPDIR:-/tmp}/oca_source_release.XXXXXX") || exit 1
trap 'rm -rf -- "${W}"' EXIT
git -C "${HERE}" archive --format=tar --prefix="${NAME}/" "${REV}" | tar -x -C "${W}" || { echo "ERROR - git archive failed" >&2; exit 1; }
# source only: no ELF, no object or library file, no executable that is not a script
BAD=$(find "${W}" -type f \( -name '*.o' -o -name '*.a' -o -name '*.so' -o -name '*.so.*' -o -name '*.exe' -o -name '*.dll' \
      -o -name '*.whl' -o -name '*.pyc' \) -print; find "${W}" -type f -exec sh -c 'head -c4 "$1" | grep -q "^.ELF" && echo "$1"' _ {} \;)
[ -z "${BAD}" ] || { echo "ERROR - binaries in the release (source code only):"; echo "${BAD}" | sed "s|${W}/||"; exit 1; }
N=$(find "${W}/${NAME}" -type f | wc -l)
echo "${NAME}: ${N} files from ${REV:0:12}"
if [ ${GO} -ne 1 ]; then
    echo "dry run: would write ${OUT}/${NAME}.tar.gz, ${NAME}.zip, their .sha256 and SHA256SUMS (add --go)"
    exit 0
fi
[ -e "${OUT}" ] && { echo "ERROR - ${OUT} exists" >&2; exit 1; }
mkdir -p "${OUT}" || exit 1
git -C "${HERE}" archive --format=tar.gz --prefix="${NAME}/" -o "${OUT}/${NAME}.tar.gz" "${REV}" || exit 1
git -C "${HERE}" archive --format=zip --prefix="${NAME}/" -o "${OUT}/${NAME}.zip" "${REV}" || exit 1
(cd "${OUT}" && for f in "${NAME}.tar.gz" "${NAME}.zip"; do sha256sum "$f" > "$f.sha256"; done && cat ./*.sha256 > SHA256SUMS && sha256sum -c SHA256SUMS) || exit 1
ls -l "${OUT}"
