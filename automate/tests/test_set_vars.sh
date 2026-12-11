#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# test_set_vars.sh: set_vars.sh defaults, presets and the OCA_DATA / OCAdata pairing. Runs in clean shells.
REPO=$(cd "$(dirname "$0")/../.." && pwd)
bad=0
expect() {  # NAME GOT WANT
    if [ "$2" = "$3" ]; then echo "ok   $1"; else echo "FAIL $1: got '$2' want '$3'"; bad=1; fi
}
run() { env -i HOME=/tmp/oca_home PATH="${PATH}" "$@" bash -c ". '${REPO}/bash/env/set_vars.sh'; echo \"\${OCA_DATA}|\${OCAdata}|\${OCAdb}|\${OCA_HOME}|\${TZ}\""; }

expect default "$(run)" "/tmp/oca_home/oca_data|/tmp/oca_home/oca_data|/tmp/oca_home/oca_data/db|${REPO}|America/New_York"
expect oca_data "$(run OCA_DATA=/x/d | cut -d'|' -f1-3)" "/x/d|/x/d|/x/d/db"
expect ocadata "$(run OCAdata=/x/o | cut -d'|' -f1-2)" "/x/o|/x/o"
expect preset_db "$(run OCA_DATA=/x/d OCAdb=/z/db | cut -d'|' -f3)" "/z/db"
out=$(env -i HOME=/tmp/oca_home PATH="${PATH}" OCA_DATA=/tmp/oca_home/none bash "${REPO}/bash/env/make_oca_dirs.sh")
expect make_dirs_dry_run "$(echo "${out}" | tail -1)" "(dry run: add --go to make them)"
[ -e /tmp/oca_home/none ] && { echo "FAIL dry run made a folder"; bad=1; }
exit "${bad}"
