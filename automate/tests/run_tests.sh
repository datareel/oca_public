#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# run_tests.sh: every oca_public test suite, on a scratch data root (never the live ~/oca_data).
#
#   automate/tests/run_tests.sh             all suites + the shell checks + readme_check
#   automate/tests/run_tests.sh oca_common  one package's suite
#
# OCA_DATA, OCAdata and every folder variable point into a new temp folder that is removed at the end.
# Exit 0 only when everything passed. No test is skipped.

set -u
REPO=$(cd "$(dirname "$0")/../.." && pwd)
SCRATCH=$(mktemp -d "${TMPDIR:-/tmp}/oca_tests.XXXXXX") || exit 2
trap 'rm -rf -- "${SCRATCH}"' EXIT
for v in OCA_PROD_DATA OCA_CORE_MAIN_DATA OCAdata OCAetc OCAdb OCAvar OCAproc OCAlogs OCAcores OCAscreeners OCAprofiles OCAtrading OCA_CORE; do
    unset "${v}"
done
export OCA_DATA="${SCRATCH}/oca_data" OCA_HOME="${REPO}" OCA_NODE=testnode
# never the real secrets database or a real key: jobs skip oca_keys.sh, drsecrets sees an empty folder
unset $(compgen -v | grep -E '^(COINBASE_|CRYPTOPANIC_|CRYPTOCOMPARE_|COINGECKO_|DRSECRETS_|OCA_KEYS_)')
export OCA_KEYS_SKIP=1 DRSECRETS_DIR="${SCRATCH}/drsecrets"
. "${REPO}/bash/env/set_vars.sh"
case "${OCA_DATA}" in
    "${SCRATCH}"/*) ;;
    *) echo "refusing: OCA_DATA is not the scratch folder (${OCA_DATA})"; exit 2 ;;
esac

# never the person's own keys store (oca_keys): a key a test needs is in its own environment
export OCA_KEYS_DB=/nonexistent/oca_keys.ehd
PY=${PYTHON:-python3}
bad=0
pkgs=${1:-$(cd "${REPO}/python" && ls -d */tests 2>/dev/null | sed 's#/tests##')}
for p in ${pkgs}; do
    echo "== ${p}"
    (cd "${REPO}/python" && "${PY}" -m unittest discover -s "${p}/tests" -t . ) || bad=1
done

if [ $# -eq 0 ]; then
    echo "== shell: set_vars.sh"
    for t in "${REPO}"/automate/tests/test_*.sh; do
        [ -f "${t}" ] || continue
        bash "${t}" || { echo "FAIL ${t}"; bad=1; }
    done
    echo "== readme_check"
    (cd "${REPO}" && automate/readme_check.sh) || bad=1
fi
[ "${bad}" = 0 ] && echo "== all passed" || echo "== FAILED"
exit "${bad}"
