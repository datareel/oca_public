#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# set_vars_env_test.sh: bash/env/set_vars.sh reads $OCA_DATA/etc/oca.env with bash only (performance review 12/04);
# this checks it gives the same variables as the sed version it replaced (kept below as old_read), on a scratch
# OCA_DATA with the awkward lines (export, spaces, quotes, comments, '=' in a value, a bad name, no final newline).
#   automate/tests/set_vars_env_test.sh        exit 0 = the same
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d) || exit 1
trap 'rm -rf "${T}"' EXIT
mkdir -p "${T}/etc"
printf '%s\n' '# a comment' '' 'OCA_T_A=plain' '  export   OCA_T_B = spaced value  ' 'OCA_T_C="double quoted"' \
    "OCA_T_D='single quoted'" 'OCA_T_E=a=b=c' 'BAD-NAME=x' 'OCA_T_F=' "OCA_T_G=\"'both'\"" \
    '	OCA_T_I	=	tabbed	' 'OCA_T_J="unbalanced' '#OCA_T_K=commented' > "${T}/etc/oca.env"
printf 'OCA_T_L=no newline' >> "${T}/etc/oca.env"
old_read() {
    while IFS='=' read -r _k _v; do
        _k=$(echo "${_k}" | sed -e 's/^[[:space:]]*export[[:space:]]\+//' -e 's/[[:space:]]*$//' -e 's/^[[:space:]]*//')
        case "${_k}" in ''|\#*|*[!A-Za-z0-9_]*) continue ;; esac
        _v=$(echo "${_v}" | sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' -e "s/^\"\(.*\)\"$/\1/" -e "s/^'\(.*\)'$/\1/")
        [ -z "${!_k:-}" ] && export "${_k}=${_v}"
    done < "${OCA_DATA}/etc/oca.env"
}
dump() { env | grep '^OCA_T_' | LC_ALL=C sort; }
OLD=$(env -i HOME="${HOME}" PATH="${PATH}" OCA_DATA="${T}" bash -c "$(declare -f old_read dump); old_read; dump")
NEW=$(env -i HOME="${HOME}" PATH="${PATH}" OCA_DATA="${T}" bash -c ". '${HERE}/../../bash/env/set_vars.sh'; $(declare -f dump); dump")
# one known difference, a fix: the sed version lost a value that echo takes for an option (OCA_X=-n became empty)
printf 'OCA_T_H=-n\n' > "${T}/etc/oca.env"
H=$(env -i HOME="${HOME}" PATH="${PATH}" OCA_DATA="${T}" bash -c ". '${HERE}/../../bash/env/set_vars.sh'; printf %s \"\${OCA_T_H}\"")
[ "${H}" = "-n" ] || { echo "FAIL set_vars: OCA_T_H=-n read as '${H}'"; exit 1; }
# 12/23/2026: a value that came from oca.env follows the file in a later job (a long-running manager carries the old
# one); a line taken out drops its variable; a variable set by hand still wins
printf 'OCA_T_X=one\nOCA_T_Y=keep\n' > "${T}/etc/oca.env"
L=$(env -i HOME="${HOME}" PATH="${PATH}" OCA_DATA="${T}" OCA_T_Z=byhand bash -c ". '${HERE}/../../bash/env/set_vars.sh'; printf 'OCA_T_X=two\nOCA_T_Z=file\n' > '${T}/etc/oca.env'; bash -c \". '${HERE}/../../bash/env/set_vars.sh'; printf '%s|%s|%s' \\\"\\\${OCA_T_X}\\\" \\\"\\\${OCA_T_Y-unset}\\\" \\\"\\\${OCA_T_Z}\\\"\"")
[ "${L}" = "two|unset|byhand" ] || { echo "FAIL set_vars live oca.env: got '${L}', want two|unset|byhand"; exit 1; }
if [ "${OLD}" = "${NEW}" ]; then echo "PASS set_vars oca.env: $(echo "${NEW}" | wc -l) variables the same"; exit 0; fi
echo "FAIL set_vars oca.env differs"; diff <(echo "${OLD}") <(echo "${NEW}"); exit 1
