#!/bin/bash
# Copyright (c) 2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# run_oca_keys_tests.sh [--prod DIR] - the key store's parity: oca_prod's own `oca_keys` end to end test
# (automate/tests/run_oca_keys_cli_tests.sh, its made-up cloud CLIs in automate/tests/keys_fakes) run against the
# Python twin (python3 -m oca_keys): the same commands, options, messages and exit codes. A scratch EPDB database,
# made-up values; skipped when epdb_auth_tool is not installed. DIR: an oca_prod tree (default: the oca_prod/ copy).
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
PROD="${HERE}/oca_prod"
[ "${1:-}" = "--prod" ] && PROD=$2
T=$(mktemp -d "${TMPDIR:-/tmp}/oca_keys_py.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
cat > "$T/oca_keys" <<WRAP
#!/bin/bash
PYTHONPATH="${HERE}/python" exec python3 -m oca_keys "\$@"
WRAP
chmod 700 "$T/oca_keys"
bash "${PROD}/automate/tests/run_oca_keys_cli_tests.sh" "$T/oca_keys" "${PROD}/automate/tests/keys_fakes"
