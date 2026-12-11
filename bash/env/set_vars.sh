#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# set_vars.sh: the only place OCA paths are set (oca_public). Source it: . bash/env/set_vars.sh
#
# Every value can be preset in the environment (a test, a dev core or another node sets its own), so the same
# checkout runs on the workstation now and on the OCA cloud VM later with no code change.
#
#   OCA_HOME   this checkout (worked out from this file's place)
#   OCA_DATA   the one data root (OCAdata is the same value, the name the old scripts use); default the production
#              root: OCA_PROD_DATA when set (oca_prod's crontab sets it), else ~/oca_data
#   OCA_NODE   the node name written in logs and status files, default the short host name
#   OCA_CORE   the model core (empty = the registry's production core)
#   OCA_OSA_REPO  the OSA checkout whose news automate/oca_osa_news.sh reads (default ~/git/osa_prod)
#
# Data layout under OCA_DATA (bash/env/make_oca_dirs.sh makes it):
#   etc/   settings      db/   object databases (only databases)    var/   caches and work files (temporary)
#   proc/  process state logs/  logs (temporary)                     cores/ dev core roots
#   screeners/ profiles/ trading/   model output, the same names open_crypto writes
#
# NOTICE: Any program included in this distribution is only for data analysis. It is not financial advice.

if [ -z "${TZ:-}" ]; then
    export TZ="America/New_York"
fi

if [ -z "${OCA_HOME:-}" ]; then
    OCA_HOME=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
    export OCA_HOME
fi

# OCA_DATA and OCAdata are one value: whichever is set wins, else the production root (OCA_PROD_DATA, else ~/oca_data)
if [ -z "${OCA_DATA:-}" ]; then
    export OCA_DATA="${OCAdata:-${OCA_PROD_DATA:-${HOME}/oca_data}}"
fi
export OCAdata="${OCA_DATA}"

if [ -z "${OCA_NODE:-}" ]; then
    OCA_NODE=$(hostname -s 2>/dev/null || echo node)
    export OCA_NODE
fi

export OCA_BASH_HOME="${OCA_BASH_HOME:-${OCA_HOME}/bash}"
export OCA_PYTHON_HOME="${OCA_PYTHON_HOME:-${OCA_HOME}/python}"
export OCAetc="${OCAetc:-${OCA_DATA}/etc}"
# the OSA checkout whose news database automate/oca_osa_news.sh reads (read only; osa_prod is the only OSA that runs)
export OCA_OSA_REPO="${OCA_OSA_REPO:-${HOME}/git/osa_prod}"
# the OSA event bus folder (osa_prod cpp/osa_news_hot/bus.h; read only; the CIP managers' event_wake, 12/08/2026)
export OCA_OSA_BUS="${OCA_OSA_BUS:-${HOME}/osa_data/news/bus}"
export OCAdb="${OCAdb:-${OCA_DATA}/db}"
export OCAvar="${OCAvar:-${OCA_DATA}/var}"
export OCAproc="${OCAproc:-${OCA_DATA}/proc}"
export OCAlogs="${OCAlogs:-${OCA_DATA}/logs}"
export OCAcores="${OCAcores:-${OCA_DATA}/cores}"
export OCAscreeners="${OCAscreeners:-${OCA_DATA}/screeners}"
export OCAprofiles="${OCAprofiles:-${OCA_DATA}/profiles}"
export OCAtrading="${OCAtrading:-${OCA_DATA}/trading}"

case ":${PYTHONPATH:-}:" in
    *":${OCA_PYTHON_HOME}:"*) ;;
    *) export PYTHONPATH="${OCA_PYTHON_HOME}${PYTHONPATH:+:${PYTHONPATH}}" ;;
esac
