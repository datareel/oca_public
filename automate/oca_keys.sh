# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_keys.sh - SOURCED (never run): the API keys of an OCA job, from the encrypted secrets database (EPDB) only,
# the same key setup as OSA's osa_keys.sh (owner 11/19: "The keys go in an encrypted database", "As the OSA project
# on the key setup", "need to use EPDB for the keys and on AWS it unlocks using the KMS"; AWS was lost 12/01/2026, the backup
# nodes now unlock an encrypted node key instead of KMS).
#
#   . automate/oca_keys.sh                        the job's groups (OCA_KEYS_GROUPS, default: crypto-news coingecko)
#   . automate/oca_keys.sh crypto-news coingecko  these groups (automate/drsecrets.sh group names)
#
# The database is DRSECRETS_DIR (default ~/.drsecrets; drsecrets.conf picks how this host opens it: master on the
# workstation, file (an encrypted per-node RSA slot, unlocked from the workstation) on the backup nodes, which
# hold the standby store without the live-trading keys: osa_prod docs/standby_nodes.md). The keys go into the environment of the job that sources this file, never to a file, an
# argv or a log. There is no plain-text fallback: a database that can't be read prints an ERROR line naming the
# groups (never a value), and a key it lacks stays unset, so that source reports "not configured" and the job goes
# on with the sources that need no key. oca_public never holds the Coinbase trading key (COINBASE_TRADE_*), on
# any core: DEV trades virtually; the key is oca_prod's only (review 11/21 S7).
_ock_known=" coinbase crypto-news coingecko coinmarketcap freecryptoapi gemini upload "      # never coinbase-trade: DEV trades virtually (review 11/21 S7)
_ock_groups=""
for _ock_w in "$@"; do
    case "${_ock_known}" in *" ${_ock_w} "*) _ock_groups="${_ock_groups} ${_ock_w}" ;; esac
done
[ -z "${_ock_groups}" ] && _ock_groups=" ${OCA_KEYS_GROUPS:-crypto-news coingecko}"
_ock_drs=${OCA_KEYS_DRSECRETS:-$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/drsecrets.sh}
_ock_dir=${DRSECRETS_DIR:-${HOME}/.drsecrets}
if [ ! -f "${_ock_dir}/drsecrets.conf" ]; then
    echo "ERROR - oca_keys: no secrets database setup in ${_ock_dir} (drsecrets.conf): the${_ock_groups} keys are not loaded" >&2
elif ! source "${_ock_drs}" ${_ock_groups} > /dev/null 2>&1; then
    echo "ERROR - oca_keys: the secrets database did not load${_ock_groups} (${_ock_drs} check)" >&2
fi
unset COINBASE_TRADE_API_KEY COINBASE_TRADE_API_SECRET    # DEV is virtual only, on every core (review 11/21 S7)
unset _ock_known _ock_groups _ock_w _ock_drs _ock_dir
true
