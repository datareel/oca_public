#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_run.sh: the one entry point cron and the operator use for every oca_public job.
#
#   automate/oca_run.sh [--core NAME] JOB [args...]
#
# JOB:  market_follow  one market data download pass (only the primary_download repo: oca_market/follow.py), the
#                  crypto market regime (oca_market/regime.py), then the realtime events feed
#       cip        one CIP run (python3 -m oca_cip); cip_feed: its CIP run DB feed (stamp from cip_market.json)
#       cone_forecast | cone_score | cone_fit, tam_cone_forecast | fam_cone_forecast | tam_cone_fit | fam_cone_fit
#       regression_fit   the CIP and trader regression fits
#       validate   replay yesterday's list (oca_cip --validate), then yesterday's loss review and journal
#       trader_cycle | shorts_cycle | flatten   a trader cycle / a shorts cycle / the 23:55 flatten of both, then the
#                  learning feeds, the loss review (oca_trader/loss_review.py) and the journal feeds of both books
#       trader | shorts   the trader / the short side by hand (ARGS --mode virtual; DEV is virtual only)
#       winter_cycle   the winter book (python3 -m oca_winter cycle; the trader manager runs it when winter_enabled)
#       winter         python3 -m oca_winter cycle|status
#       event_wake     an OSA event bus wake (a CIP manager with event_wake): the core's AI trade plan at once with the
#                      new events (oca_cores.agent run --point trade_plan --event; $OCA_OSA_BUS, 12/08/2026)
#       tam | fam  one TAM / FAM run, then the hold trader follows its plans (python -m oca_trader hold); an AI policy
#                  core (etc/agent_policy.on, 11/27): its agent's hold_plan instead of the model run
#       news       fetch the news (skipped when PROD downloads), the runner / dump cases, the news DB feed
#       osa_news   OSA's news database as an input: its new items for the crypto-linked listings (automate/oca_osa_news.sh,
#                  read only on the OSA side) -> var/oca_osa_news/items/YYYY-MM-DD.jsonl (12/02/2026)
#       patterns   the pattern study (weekly)
#       check      the process check (oca_ops), then the settings history feed
#       db_import  oca_prod's daily database import (a no-op here)
#       pl_report  the daily P/L report by core and book (automate/oca_pl_report.py: the data root and its cores/,
#                  var/oca_pl_report/<day>.md; oca_prod mails and pushes it at 23:59, DEV only writes it; 12/21/2026)
#       site_export  the ocacore.com site export (python3 -m oca_cores.site_export: $OCA_DATA/ocacore/oca_cores.json,
#                  oca_prod's oca_cores site twin); DEV writes only its own data root and never uploads it
#
# Data root: the core's (oca_cores registry). The main root is production's (oca_prod since the 11/20 switch:
# OCA_PROD_DATA, else ~/oca_data), so oca_public jobs refuse it unless OCA_ALLOW_MAIN=1: use --core dev
# (or OCA_CORE=dev), whose data is $OCA_DATA/cores/dev. One run per job and core at a time (flock).
# Logs: $OCAlogs/<job>_<stamp>.log. Exit: the job's code; 3 = another run of this job is active.
#
# NOTICE: Any program included in this distribution is only for data analysis. It is not financial advice.

set -u
HERE=$(cd "$(dirname "$0")" && pwd)
CORE=${OCA_CORE:-}
if [ "${1:-}" = "--core" ]; then CORE=${2:-}; shift 2; fi
JOB=${1:-}; shift || true
[ -n "${JOB}" ] || { sed -n '6,24p' "$0"; exit 64; }

. "${HERE}/../bash/env/set_vars.sh"
PY=${OCA_PYTHON:-python3}
PRODROOT=$("${PY}" -c 'from oca_cores import registry as r; print(r.main_data_dir())')
if [ ! -d "${PRODROOT}" ]; then    # never create a production root: a missing one is a wrong OCA_PROD_DATA / OCA_DATA
    echo "refusing: the production data root ${PRODROOT} does not exist (OCA_PROD_DATA / OCA_DATA)"
    exit 64
fi
# point every variable at the core's root (nothing changes for the production core)
if [ -n "${CORE}" ]; then
    ENVLINES=$(OCA_CORE="${CORE}" "${PY}" -m oca_cores.registry env "${CORE}") || exit 1
    eval "${ENVLINES}"
    export OCA_CORE="${CORE}"
fi
MAIN=$("${PY}" -c 'from oca_cores import registry as r; print(r.main_data_dir())')
if [ "${OCA_DATA}" = "${MAIN}" ] && [ "${OCA_ALLOW_MAIN:-0}" != "1" ]; then
    echo "refusing: ${JOB} would write the main data root ${MAIN} (the production oca_prod's); use --core dev"
    exit 64
fi
# the main root's folders are gated by flags/writers/<folder> (oca_prod's shared tool); a dev core's root is not
. "${HERE}/oca_data_flags.sh"
if [ "${OCA_DATA}" = "${MAIN}" ]; then
    case "${JOB}" in
        cip|cip_feed|validate|tam|fam|tam_cone_forecast|fam_cone_forecast) FOLDERS="screeners" ;;
        trader_cycle|shorts_cycle|winter_cycle|winter|flatten|trader|shorts) FOLDERS="trading" ;;
        *) FOLDERS="var" ;;
    esac
    oca_data_gate "${JOB}" write ${FOLDERS} || exit 0
fi
# API keys from the encrypted secrets database only (oca_keys.sh, OSA's key setup: EPDB, KMS unlock on AWS), for the
# jobs whose sources take one; a missing key leaves that source "not configured", never a plain-text file
case "${JOB}" in
    news|breaking) KEYGROUPS="crypto-news coingecko" ;;
    market_follow) KEYGROUPS="coingecko coinmarketcap"       # the regime: CoinMarketCap backs up Fear & Greed and dominance
        case "${CORE}" in gemini*) KEYGROUPS="${KEYGROUPS} gemini" ;; esac ;;   # a gemini core's agent (oca_agent_gemini.py)
    event_wake) case "${CORE}" in gemini*) KEYGROUPS="gemini" ;; *) KEYGROUPS="" ;; esac ;;   # a gemini core's agent
    cip|tam|fam) KEYGROUPS="coingecko"
        case "${JOB}:${CORE}" in tam:gemini*|fam:gemini*) KEYGROUPS="${KEYGROUPS} gemini" ;; esac ;;   # a gemini core's hold_plan
    *) KEYGROUPS="" ;;
esac
if [ -n "${KEYGROUPS}" ] && [ "${OCA_KEYS_LOADED:-}" != "${KEYGROUPS}" ] && [ "${OCA_KEYS_SKIP:-0}" != "1" ]; then
    . "${HERE}/oca_keys.sh" ${KEYGROUPS}
    export OCA_KEYS_LOADED="${KEYGROUPS}"
fi
mkdir -p "${OCAlogs}" "${OCAproc}"
STAMP=$(date +%Y%m%d_%H%M%S)
LOG="${OCAlogs}/${JOB}_${STAMP}.log"
exec 9>"${OCAproc}/${JOB}.lock"
flock -n 9 || { echo "another ${JOB} run is active"; exit 3; }

run() { echo "+ $*" >>"${LOG}"; "$@" >>"${LOG}" 2>&1; }
stamp() { date +%s > "${OCAproc}/.${JOB}.last.tmp" && mv -f "${OCAproc}/.${JOB}.last.tmp" "${OCAproc}/${JOB}.last"; }

echo "${JOB} start $(date '+%F %T %Z') core=${CORE:-production} data=${OCA_DATA}" >"${LOG}"
RC=0
case "${JOB}" in
    cip)
        run "${PY}" -m oca_cip "$@"; RC=$?
        # the AI agent core (11/24, oca_cores/agent.py): its pick_review after each CIP run of an agent core
        if [ "${RC}" = 0 ] && [ -n "${CORE}" ]; then
            command -v claude >/dev/null 2>&1 || PATH="${PATH}:${HOME}/.local/bin"
            run "${PY}" -m oca_cores.agent run --core "${CORE}" --point pick_review || true
        fi ;;
    market_follow)
        # an ai_trader core (11/25, oca_cores/agent.py): its trade plan when due (every_min inside its windows)
        if [ -n "${CORE}" ]; then
            command -v claude >/dev/null 2>&1 || PATH="${PATH}:${HOME}/.local/bin"
            run "${PY}" -m oca_cores.agent run --core "${CORE}" --point trade_plan --due || true
        fi
        oca_data_gate market_follow download >/dev/null || exit 0
        run "${PY}" -m oca_market.follow; RC=$?
        run "${PY}" -m oca_market.regime refresh || RC=1
        run "${PY}" -m oca_db feed realtime --core "${CORE:-public}" || RC=1 ;;
    cip_feed)
        CSTAMP=$("${PY}" -c 'import json,os,datetime
m=json.load(open(os.path.join(os.environ["OCAscreeners"],"cip","reports","cip_market.json")))
print(datetime.datetime.strptime(m["Generated"],"%Y-%m-%d %H:%M:%S").strftime("%Y%m%d_%H%M%S"))') || exit 1
        run "${PY}" -m oca_db feed cip --stamp "${CSTAMP}" --core "${CORE:-public}"; RC=$? ;;
    cone_forecast)
        run "${PY}" -m oca_cone forecast; RC=$? ;;
    cone_score)
        run "${PY}" -m oca_cone score "$@"; RC=$? ;;
    cone_fit)
        run "${PY}" -m oca_cone fit; RC=$? ;;
    tam_cone_forecast|fam_cone_forecast)
        if [ -n "${CORE}" ] && [ -e "${OCAetc}/agent_policy.on" ]; then      # an AI policy core: no model run of its own
            echo "an AI policy core: the hold model's cone runs on the production root" >>"${LOG}"; RC=0
        else
            run "${PY}" -m oca_cone forecast --model "${JOB%%_*}"; RC=$?
        fi ;;
    tam_cone_fit|fam_cone_fit)
        run "${PY}" -m oca_cone fit --model "${JOB%%_*}"; RC=$? ;;
    regression_fit)
        run "${PY}" -m oca_regression fit cip && run "${PY}" -m oca_regression fit trader --mode virtual; RC=$? ;;
    trader_cycle)
        run "${PY}" -m oca_trader cycle --mode virtual; RC=$?
        run "${PY}" -m oca_trader report --mode virtual || RC=1 ;;     # the trader page stays current (as prod)
    shorts_scan)
        run "${PY}" -m oca_trader.shorts scan --mode virtual; RC=$? ;;
    shorts_cycle)
        run "${PY}" -m oca_trader.shorts cycle --mode virtual; RC=$? ;;
    winter_cycle)
        # the winter book (12/08): trend shorts + flush longs on the perpetual coins, and an AI core's own shorts
        # (ai_shorts, 12/09), virtual perps (python/oca_winter)
        run "${PY}" -m oca_winter cycle; RC=$? ;;
    winter)
        [ $# -ge 1 ] || set -- status
        run "${PY}" -m oca_winter "$@"; RC=$? ;;
    event_wake)
        # an OSA event bus wake (12/08, oca_managers/manager.py _event_bus): the core's AI trade plan at once with the
        # new events in its context (the command checks the kill switch, the windows and the cost cap; "off" for a
        # core without an agent); the trader manager's next cycle places it
        if [ -n "${CORE}" ]; then
            command -v claude >/dev/null 2>&1 || PATH="${PATH}:${HOME}/.local/bin"
            run "${PY}" -m oca_cores.agent run --core "${CORE}" --point trade_plan --event; RC=$?
        fi ;;
    flatten)
        run "${PY}" -m oca_trader flatten --mode virtual; RC=$?
        run "${PY}" -m oca_trader report --mode virtual || RC=1
        run "${PY}" -m oca_db feed learn --mode virtual --core "${CORE:-public}" || RC=1
        run "${PY}" -m oca_trader.shorts flatten --mode virtual || RC=1
        run "${PY}" -m oca_db feed learn --mode virtual_futures --core "${CORE:-public}" || RC=1
        run "${PY}" -m oca_trader.loss_review --mode virtual || RC=1     # every loss of both books, then the journal
        run "${PY}" -m oca_db feed journal --mode virtual --core "${CORE:-public}" || RC=1
        run "${PY}" -m oca_db feed journal --mode virtual_futures --core "${CORE:-public}" || RC=1
        # an ai_trader core's nightly review (11/25, oca_cores/agent.py nightly_tune: proposals, applied inside ranges
        # only with etc/agent_self_tune.on, and shared lessons): once a day, detached so the flatten job ends within
        # its time limit; "off" or "skipped" for every other core (oca_prod's oca_run.sh flatten)
        if [ -n "${CORE}" ]; then
            command -v claude >/dev/null 2>&1 || PATH="${PATH}:${HOME}/.local/bin"
            echo "+ ${PY} -m oca_cores.agent run --core ${CORE} --point nightly_tune --due (detached: ${OCAlogs}/agent_tune_${STAMP}.log)" >>"${LOG}"
            setsid nohup nice -n 10 "${PY}" -m oca_cores.agent run --core "${CORE}" --point nightly_tune --due \
                >"${OCAlogs}/agent_tune_${STAMP}.log" 2>&1 < /dev/null 9>&- &
        fi ;;
    trader)
        [ $# -ge 1 ] || set -- cycle
        run "${PY}" -m oca_trader "$@" --mode virtual; RC=$?
        if [ "$1" = "flatten" ]; then
            run "${PY}" -m oca_db feed learn --mode virtual --core "${CORE:-public}" || RC=1
        fi ;;
    shorts)
        [ $# -ge 1 ] || set -- cycle
        run "${PY}" -m oca_trader.shorts "$@" --mode virtual; RC=$? ;;
    tam|fam)
        if [ -n "${CORE}" ] && [ -e "${OCAetc}/agent_policy.on" ]; then
            # an AI policy core (11/27, oca_cores/agent.py hold_plan): its agent names its own holds from the production
            # model's picks, candidates and plans, then its hold trader follows them on virtual_<model>
            run "${PY}" -m oca_cores.agent run --core "${CORE}" --point hold_plan --model "${JOB}"; RC=$?
            [ ${RC} -eq 1 ] && RC=0       # a refused plan keeps the earlier plans; the trader still follows them
        else
            run "${PY}" -m "oca_${JOB}" "$@"; RC=$?
        fi
        if [ ${RC} -eq 0 ] || [ ${RC} -eq 2 ]; then      # the plans followed on the model's virtual account
            run "${PY}" -m oca_trader hold --model "${JOB}" || RC=1
        fi ;;
    news)
        run "${PY}" -m oca_news fetch && run "${PY}" -m oca_news learn && run "${PY}" -m oca_db feed news; RC=$? ;;
    osa_news)
        run "${HERE}/oca_osa_news.sh" "$@"; RC=$? ;;
    scoreboard)
        run "${PY}" -m oca_cores.scoreboard; RC=$? ;;      # the core scoreboard (oca_prod runs it nightly and alerts)
    site_export)
        run "${PY}" -m oca_cores.site_export; RC=$? ;;
    pl_report)
        # the daily P/L report by core and book (12/21/2026, the owner: profitability first; oca_prod's pl_report twin):
        # the data root's books and its cores' books, written only (DEV has no alert sender)
        run "${PY}" "${HERE}/oca_pl_report.py" "$@"; RC=$? ;;     # the main root; never uploaded from DEV
    breaking)
        # every 5 min (owner 11/23): fetch, then var/oca_news/breaking.json (oca_prod sends the alerts)
        run "${PY}" -m oca_news fetch; RC=$?
        run "${PY}" -m oca_news breaking || RC=1 ;;
    validate)
        run "${PY}" -m oca_cip --validate "$@"; RC=$?
        YDAY=$(TZ=America/New_York date -d yesterday +%F)
        run "${PY}" -m oca_trader.loss_review --day "${YDAY}" --mode virtual || RC=1    # finishes the open windows
        run "${PY}" -m oca_db feed journal --day "${YDAY}" --mode virtual --core "${CORE:-public}" || RC=1 ;;
    patterns)
        run "${PY}" -m oca_patterns study "$@"; RC=$? ;;
    check)
        run "${PY}" -m oca_ops check "$@"; RC=$?
        run "${PY}" -m oca_db feed settings || RC=1 ;;
    db_import)
        echo "db_import is oca_prod's job (the C++ object databases); nothing to do in DEV" | tee -a "${LOG}"; RC=0 ;;
    *)
        echo "unknown job ${JOB}" | tee -a "${LOG}"; exit 64 ;;
esac
{ [ ${RC} -eq 0 ] || [ ${RC} -eq 2 ]; } && stamp
echo "${JOB} end rc=${RC} $(date '+%F %T %Z')" >>"${LOG}"
exit ${RC}
