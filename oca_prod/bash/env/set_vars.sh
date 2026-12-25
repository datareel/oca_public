#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# set_vars.sh - the OCA environment: the only place oca_prod names paths. Source it; every automate/ script does.
# Names shared with oca_public: OCA_HOME (the checkout), OCA_DATA = OCAdata (the data root), OCA_NODE (node name),
# OCA_CORE (the model core), TZ=America/New_York, and the folders OCAetc .. OCAtrading.
# Node settings go in ${OCA_DATA}/etc/oca.env (KEY=VALUE); a variable already set wins over the file, except one that
# came from the file itself (OCA_ENV_FROM_FILE names those): a long-running manager carries the values the file had at
# its start into every job, so the file wins for them and a line taken out drops its variable (owner 12/23/2026: a
# change to oca.env applies to the next job, no restart).
# Moving OCA to another node (the future OCA AWS VM) = clone, build, cpp/bin/oca_selftest, restore oca_data.

if [ -z "${TZ:-}" ]; then
    export TZ="America/New_York"
fi

# OCA_DATA and OCAdata are one value (oca_public's names): whichever is set wins, else ~/oca_data
if [ -z "${OCA_DATA:-}" ]; then
    export OCA_DATA="${OCAdata:-${HOME}/oca_data}"
fi
export OCAdata="${OCA_DATA:-}"

# Node settings from oca.env, only for names not already set (or set by the file before: OCA_ENV_FROM_FILE)
_from=" ${OCA_ENV_FROM_FILE:-} "
_seen=" "
if [ -f "${OCA_DATA:-}/etc/oca.env" ]; then
    # bash only, no sed per line (performance review 12/04: every job sources this file, ~30,000 times a day); the same
    # trimming as the sed version it replaced (automate/tests/set_vars_env_test.sh checks both give the same values)
    while IFS='=' read -r _k _v; do
        _k=${_k#"${_k%%[![:space:]]*}"}; _k=${_k%"${_k##*[![:space:]]}"}
        if [[ "${_k}" =~ ^export[[:space:]]+(.*)$ ]]; then _k=${BASH_REMATCH[1]}; fi
        case "${_k}" in ''|\#*|*[!A-Za-z0-9_]*) continue ;; esac
        [[ "${_seen}" == *" ${_k} "* ]] && continue      # a name given twice: the first line, as before
        _v=${_v#"${_v%%[![:space:]]*}"}; _v=${_v%"${_v##*[![:space:]]}"}
        if [[ "${_v}" =~ ^\"(.*)\"$ ]]; then _v=${BASH_REMATCH[1]}; fi
        if [[ "${_v}" =~ ^\'(.*)\'$ ]]; then _v=${BASH_REMATCH[1]}; fi
        if [ -z "${!_k:-}" ] || [[ "${_from}" == *" ${_k} "* ]]; then export "${_k}=${_v}"; _seen="${_seen}${_k} "; fi
    done < "${OCA_DATA:-}/etc/oca.env"
    unset _k _v
fi
for _k in ${_from}; do
    case "${_k}" in *[!A-Za-z0-9_]*|OCA_DATA|OCAdata|OCA_HOME|OCA_CORE) continue ;; esac
    [[ "${_seen}" == *" ${_k} "* ]] || unset "${_k}"
done
_seen=${_seen# }; _seen=${_seen% }
if [ -n "${_seen}" ]; then export OCA_ENV_FROM_FILE="${_seen}"; else unset OCA_ENV_FROM_FILE; fi
unset _from _seen

if [ -z "${OCA_HOME:-}" ]; then
    export OCA_HOME="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
fi

export OCA_BASH_HOME=${OCA_HOME:-}/bash
export OCA_CPP_HOME=${OCA_HOME:-}/cpp
export OCA_PYTHON_HOME=${OCA_HOME:-}/python
export OCA_BIN=${OCA_CPP_HOME}/bin
# the standby's replication copy hub folder (oca_repl_hub copy --into; automate/oca_repl_promote.sh)
export OCA_OBJREPL_HUB=${OCA_OBJREPL_HUB:-${HOME}/oca_objrepl_hub}
# the OSA event bus folder (osa_prod cpp/osa_news_hot/bus.h; read only; the CIP managers' event_wake, 12/08/2026)
export OCA_OSA_BUS=${OCA_OSA_BUS:-${HOME}/osa_data/news/bus}
# the DRCM cluster (automate/oca_standby_check.sh): its config, state (failback sync flags) and log folders, the
# client, and the drtrade site files in git (claude_code_docs drtrade_drcm_site)
export OCA_DRCM_ETC=${OCA_DRCM_ETC:-/etc/drcm}
export OCA_DRCM_VAR=${OCA_DRCM_VAR:-/var/lib/drcm}
export OCA_DRCM_LOG=${OCA_DRCM_LOG:-/var/log/drcm}
export OCA_DRCM_CROND=${OCA_DRCM_CROND:-/etc/cron.d}
export OCA_DRCM_SERVER=${OCA_DRCM_SERVER:-/usr/sbin/drcm_server}
export OCA_DRCM_SITE=${OCA_DRCM_SITE:-${HOME}/git/claude_code_docs/drtrade_drcm_site}

if [ -z "${OCA_NODE:-}" ]; then
    OCA_NODE=$(hostname -s 2>/dev/null || echo node)
    export OCA_NODE
fi

# OCA_CORE empty = the registry's production core
export OCA_CORE=${OCA_CORE:-}

# The folder names oca_public uses (each can be preset)
export OCAetc="${OCAetc:-${OCA_DATA:-}/etc}"
export OCAdb="${OCAdb:-${OCA_DATA:-}/db}"
export OCAvar="${OCAvar:-${OCA_DATA:-}/var}"
export OCAproc="${OCAproc:-${OCA_DATA:-}/proc}"
export OCAlogs="${OCAlogs:-${OCA_DATA:-}/logs}"
export OCAcores="${OCAcores:-${OCA_DATA:-}/cores}"
export OCAscreeners="${OCAscreeners:-${OCA_DATA:-}/screeners}"
export OCAprofiles="${OCAprofiles:-${OCA_DATA:-}/profiles}"
export OCAtrading="${OCAtrading:-${OCA_DATA:-}/trading}"

source ${OCA_BASH_HOME}/env/make_oca_dirs.sh
