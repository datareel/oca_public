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
# on with the sources that need no key. Only the production core (OCA_CORE empty or "production") may keep the
# Coinbase trading key (COINBASE_TRADE_*); oca_public's DEV cores trade virtually and never hold it.
_ock_known=" coinbase coinbase-trade crypto-news coingecko coinmarketcap freecryptoapi gemini upload "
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
# Trading keys (12/10/2026 safeguards): the Coinbase trade key, from the encrypted store only, for the user's own
# account; the live switch decides whether the trader uses it (TRADE_KEYS_ACCEPTED in cpp/oca_apis/cdp_auth.h).
_ock_trade_keys_accepted=1
if [ "${_ock_trade_keys_accepted}" != "1" ] && [ -n "${COINBASE_TRADE_API_KEY:-}${COINBASE_TRADE_API_SECRET:-}" ]; then
    unset COINBASE_TRADE_API_KEY COINBASE_TRADE_API_SECRET
    echo "ERROR - oca_keys: trading keys are not accepted by this source: the Coinbase trade key is not loaded" >&2
fi
case "${OCA_CORE:-production}" in
    production) ;;
    *) unset COINBASE_TRADE_API_KEY COINBASE_TRADE_API_SECRET ;;    # DEV is virtual only
esac
# The trade key only for oca_prod, and only where flags/writers/trading names oca_prod (review 11/21 S7, OSA S1's rule):
# no flag file, another repo or another writer = no trade key (fail closed)
if [ -n "${COINBASE_TRADE_API_KEY:-}${COINBASE_TRADE_API_SECRET:-}" ]; then
    _ock_ok=0
    if [ -f "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/oca_data_flags.sh" ]; then
        . "$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/oca_data_flags.sh"
        _ock_f="$(oca_flags_dir)/writers/trading"
        if [ "$(oca_repo_name)" = "oca_prod" ] && [ -f "${_ock_f}" ] && [[ " $(_oca_flag_names "${_ock_f}") " == *" oca_prod "* ]]; then _ock_ok=1; fi
    fi
    if [ ${_ock_ok} -ne 1 ]; then
        unset COINBASE_TRADE_API_KEY COINBASE_TRADE_API_SECRET
        echo "ERROR - oca_keys: the Coinbase trade key is not loaded: this repo is not the trading writer (flags/writers/trading must name oca_prod)" >&2
    fi
    unset _ock_ok _ock_f
fi
unset _ock_known _ock_groups _ock_w _ock_drs _ock_dir
true
