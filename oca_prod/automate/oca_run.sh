#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_run.sh: the one entry point cron and the operator use for every oca_prod job (oca_public's
# automate/oca_run.sh, on the C++ programs).
#
#   automate/oca_run.sh [--core NAME] JOB [args...]
#
# JOB:  market_follow  one pass of the market data download (cpp/bin/oca_market_follow): products, current-day candles,
#                      books, futures under var/oca_market (what read-only DEV reads back), then the crypto market
#                      regime (cpp/bin/oca_regime: var/oca_market/regime.json)
#       cip            one CIP run (cpp/bin/oca_cip_run)
#       cip_feed       the current CIP run into the CIP DB feed (cpp/bin/oca_feed cip)
#       cone_forecast  the forecast cones of the current list + the Forecast DB feed (cpp/bin/oca_cone forecast)
#       cone_score     score yesterday's (or --day D) forecasts (cpp/bin/oca_cone score)
#       cone_fit       refit forecast_model.json from the CIP archive (cpp/bin/oca_cone fit)
#       tam_cone_forecast | fam_cone_forecast | tam_cone_fit | fam_cone_fit   the TAM / FAM cones (oca_cone --model)
#       shorts_scan    the futures candidates for the shorts (cpp/bin/oca_shorts scan; the cip chain runs it when shorts_enabled)
#       trader_cycle | shorts_cycle | flatten   a trader cycle / a shorts cycle / the 23:55 flatten of both (+ learn feed,
#                      the loss review of both books, the journal)
#       news           read the crypto news providers, rate and store, the learning cases, the News DB feeds (cpp/bin/oca_news)
#       osa_news       OSA's news database as an input: its new items for the crypto-linked listings (automate/oca_osa_news.sh,
#                      read only on the OSA side) -> var/oca_osa_news/items/YYYY-MM-DD.jsonl (12/02/2026)
#       regression_fit the CIP regression fit (cpp/bin/oca_regression fit cip): var/oca_regression/cip/corrections.json
#       patterns       the crypto pattern study + the Patterns DB feed (cpp/bin/oca_patterns study; Sunday 02:20)
#       market_import  yesterday's OCA day from the bar cache into the market DB (once; an existing day is kept)
#       validate       replay yesterday's (or a given day's) CIP list (cpp/bin/oca_cip_validate), then the journal
#       db_import      yesterday's database feeds into the object databases and their exports (cpp/bin/oca_db)
#       tam | fam      one TAM / FAM run (cpp/bin/oca_hold), then the hold trader (oca_trader hold --model)
#       trader         the trader (cpp/bin/oca_trader ARGS --mode $OCA_TRADER_MODE; default cycle, mode virtual)
#       winter_cycle   the winter book (cpp/bin/oca_winter cycle; the trader manager runs it when winter_enabled)
#       winter         cpp/bin/oca_winter cycle|status
#       pl_report      the daily P/L report by core and book (automate/oca_pl_report.py --send; production root, 23:59)
#       event_wake     an OSA event bus wake (a CIP manager with event_wake): the core's AI trade plan at once with the
#                      new events (oca_cores agent --point trade_plan --event; $OCA_OSA_BUS, 12/08/2026)
#       shorts         the futures short side (cpp/bin/oca_shorts scan|cycle|flatten|status; virtual futures only)
#       hourly_report  the hourly CIP report: trades, P/L, today's validation so far and the confidence (cpp/bin/oca_hourly_report; email + push)
#       check          the process check (cpp/bin/oca_ops check)
#       archive        gzip the week-old run history, delete old job logs (automate/oca_archive.sh --apply; daily 01:10)
#       site_export    the ocacore.com site export (cpp/bin/oca_cores site: $OCA_DATA/ocacore/oca_cores.json, ocacore-site/1;
#                      the CIP manager at :05 :20 :35 :50 and 23:58), then its upload to the server's oca_data/ocacore/
#                      (that one file, no --delete); production root only
# The managers (automate/oca_cip_manager.sh, oca_trader_manager.sh, oca_hold_manager.sh) start these on their
# schedules; cron keeps only the managers' `ensure` lines.
#
# The trader mode comes from OCA_TRADER_MODE (oca.env): virtual (default) or paper; paper and live run only for the
# production core, and live is refused in this version (oca_trader's gate). A --core NAME runs on that core's root from
# the core registry (cpp/bin/oca_cores env: $OCA_DATA/cores/NAME, virtual only; the production core's is the main root). One run per job and core at a time (flock). Logs: $OCAlogs/<job>_<YYYYmmdd>.log, each run appended between its start and end lines (12/05; OCA_LOG_PER_RUN=1 = <job>_<stamp>.log).
# Exit: the job's code; 3 = another run of this job is active; 64 = bad arguments.

set -u
HERE=$(cd "$(dirname "$0")" && pwd)
CORE=${OCA_CORE:-}
if [ "${1:-}" = "--core" ]; then CORE=${2:-}; shift 2; fi
JOB=${1:-}; shift || true
[ -n "${JOB}" ] || { sed -n '6,21p' "$0"; exit 64; }

. "${HERE}/../bash/env/set_vars.sh"
BIN=${OCA_BIN}
if [ -n "${CORE}" ]; then
    # the core registry ($OCA_DATA/cores/registry.json) gives the core's root; the production core keeps the main root
    CORE_ENV=$("${BIN}/oca_cores" env "${CORE}") || { echo "core ${CORE} refused by the registry"; exit 64; }
    if [ -z "${CORE_ENV}" ]; then
        CORE=""          # the production core: the main root, as if no core was given
    else
        while IFS='=' read -r K V; do K=${K#export }; export "${K}=${V}"; done <<< "${CORE_ENV}"
    fi
fi
# the data flags (automate/oca_data_flags.sh, personal 11/19): who runs the primary download and who writes which folder
# of the main data root. A dev core's own root is not gated (only the production data is shared).
. "${HERE}/oca_data_flags.sh"
if [ -z "${CORE}" ]; then
    case "${JOB}" in
        market_follow|cip|news|tam|fam|patterns|shorts_scan) oca_data_gate "${JOB}" download || exit 0 ;;
    esac
    case "${JOB}" in
        cip|validate|tam|fam|shorts_scan|archive) WRITES="screeners" ;;
        trader|shorts|trader_cycle|shorts_cycle|flatten) WRITES="trading" ;;
        market_import|db_import) WRITES="db" ;;
        patterns|market_follow|cip_feed|cone_forecast|cone_score|cone_fit|tam_cone_forecast|fam_cone_forecast|tam_cone_fit|fam_cone_fit|news|osa_news|regression_fit|pl_report) WRITES="var" ;;
        *) WRITES="" ;;
    esac
    if [ -n "${WRITES}" ]; then oca_data_gate "${JOB}" write ${WRITES} || exit 0; fi
fi
# API keys from the encrypted secrets database only (oca_keys.sh, OSA's key setup: EPDB, KMS unlock on AWS; oca_public's
# groups), for the jobs whose sources take one; a missing key leaves that source "not configured", never a plain file.
# The trader job (check / status --mode live by hand), and the trader cycle / flatten of a live mode (live_preview), get
# the Coinbase trade key, production core only.
MODE=${OCA_TRADER_MODE:-virtual}
[ -n "${CORE}" ] && MODE=virtual
case "${JOB}" in
    trader_cycle|flatten) case "${MODE}" in live|live_preview) KEYGROUPS="coinbase-trade" ;; *) KEYGROUPS="" ;; esac
        [ "${JOB}" = "flatten" ] && case "${CORE}" in gemini*) KEYGROUPS="gemini" ;; esac ;;   # its nightly review
    news|breaking) KEYGROUPS="crypto-news coingecko" ;;
    event_wake) case "${CORE}" in gemini*) KEYGROUPS="gemini" ;; *) KEYGROUPS="" ;; esac ;;   # a gemini core's agent
    market_follow) KEYGROUPS="coingecko coinmarketcap"       # the regime: CoinMarketCap backs up Fear & Greed and dominance
        case "${CORE}" in gemini*) KEYGROUPS="${KEYGROUPS} gemini" ;; esac ;;   # a gemini core's agent (oca_agent_gemini.py)
    cip|tam|fam) KEYGROUPS="coingecko"
        case "${JOB}:${CORE}" in tam:gemini*|fam:gemini*) KEYGROUPS="${KEYGROUPS} gemini" ;; esac ;;   # a gemini core's hold_plan
    trader) KEYGROUPS="coinbase-trade" ;;
    *) KEYGROUPS="" ;;
esac
if [ -n "${KEYGROUPS}" ] && [ "${OCA_KEYS_LOADED:-}" != "${KEYGROUPS}" ] && [ "${OCA_KEYS_SKIP:-0}" != "1" ]; then
    . "${HERE}/oca_keys.sh" ${KEYGROUPS}
    export OCA_KEYS_LOADED="${KEYGROUPS}"
fi
mkdir -p "${OCAlogs}" "${OCAproc}"
STAMP=$(date +%Y%m%d_%H%M%S)
# a trader unit of another mode (live_preview next to virtual) has its own lock, stamp and logs
UNIT=${JOB}
case "${JOB}" in trader_cycle|flatten) [ "${MODE}" != "virtual" ] && UNIT="${JOB}_${MODE}" ;; esac
# one log per job and day, each run appended between its "start" and "end" lines (review P5, personal 12/05: a file a
# run made ~11,000 small files a day); OCA_LOG_PER_RUN=1 goes back to a file a run
LOG="${OCAlogs}/${UNIT}_$(date +%Y%m%d).log"
[ "${OCA_LOG_PER_RUN:-0}" = "1" ] && LOG="${OCAlogs}/${UNIT}_${STAMP}.log"
exec 9>"${OCAproc}/${UNIT}.lock"
flock -n 9 || { echo "another ${UNIT} run is active"; exit 3; }

run() { echo "+ $*" >>"${LOG}"; nice -n 10 "$@" >>"${LOG}" 2>&1; }
# a live unit's phone alerts (fills, kill switch, broker errors, rejects, flatten) since the last cycle: Pushover
# through automate/oca_alert_push.sh (EPDB record alerts/pushover; OCA_ALERT_PUSH=off in ~/.config/oca/alerts.env stops it)
live_alerts() {
    local A
    A=$("${BIN}/oca_trader" alerts --mode "${MODE}" 2>>"${LOG}")
    [ -n "${A}" ] || return 0
    echo "alerts: ${A}" >>"${LOG}"
    printf '%s\n' "${A}" | head -c 240 | env -u COINBASE_TRADE_API_KEY -u COINBASE_TRADE_API_SECRET "${HERE}/oca_alert_push.sh" >>"${LOG}" 2>&1 || true
}
stamp() { date +%s > "${OCAproc}/.${UNIT}.last.tmp" && mv -f "${OCAproc}/.${UNIT}.last.tmp" "${OCAproc}/${UNIT}.last"; }

echo "${JOB} start $(date '+%F %T %Z') core=${CORE:-production} data=${OCA_DATA}" >>"${LOG}"
RC=0
case "${JOB}" in
    market_follow)
        # the download pass, then the day's realtime events (market, trader, manager runs)
        run "${BIN}/oca_market_follow" "$@"; RC=$?
        run "${BIN}/oca_regime" refresh || RC=1       # the crypto market regime (var/oca_market/regime.json)
        run "${BIN}/oca_feed" realtime --core "${CORE:-public}" || RC=1
        # an ai_trader core (11/25, cpp/oca_cores/agent.h): its trade plan when due (every_min inside its windows; the
        # command checks the kill switch, the windows and the cost cap first and says "off" for every other core)
        if [ -n "${CORE}" ]; then
            command -v claude >/dev/null 2>&1 || PATH="${PATH}:${HOME}/.local/bin"
            run "${BIN}/oca_cores" agent --core "${CORE}" --point trade_plan --due || true
        fi ;;
    event_wake)
        # an OSA event bus wake (12/08, cpp/oca_managers/manager.h event_bus): the core's AI trade plan at once with the
        # new events in its context (the command checks the kill switch, the windows and the cost cap; "off" for a
        # core without an agent); the trader manager's next 60 s cycle places it
        if [ -n "${CORE}" ]; then
            command -v claude >/dev/null 2>&1 || PATH="${PATH}:${HOME}/.local/bin"
            run "${BIN}/oca_cores" agent --core "${CORE}" --point trade_plan --event; RC=$?
        fi ;;
    cip)
        run "${BIN}/oca_cip_run" "$@"; RC=$?
        # the AI agent core (11/24, cpp/oca_cores/agent.h): its pick_review after each CIP run of a core whose
        # core.json has agent.enabled (the command says "off" for every other core; never the production root)
        if [ "${RC}" = 0 ] && [ -n "${CORE}" ]; then
            command -v claude >/dev/null 2>&1 || PATH="${PATH}:${HOME}/.local/bin"
            run "${BIN}/oca_cores" agent --core "${CORE}" --point pick_review || true
        fi ;;
    cip_feed)
        run "${BIN}/oca_feed" cip --core "${CORE:-public}" "$@"; RC=$? ;;
    cone_forecast)
        run "${BIN}/oca_cone" forecast --core "${CORE:-public}" "$@"; RC=$? ;;
    cone_score)
        if [ $# -eq 0 ]; then set -- --day "$(TZ=America/New_York date -d yesterday +%F)"; fi
        run "${BIN}/oca_cone" score "$@"; RC=$? ;;
    cone_fit)
        run "${BIN}/oca_cone" fit "$@"; RC=$? ;;
    tam_cone_forecast|fam_cone_forecast)
        if [ -n "${CORE}" ] && [ -e "${OCAetc}/agent_policy.on" ]; then      # an AI policy core: no model run of its own
            echo "an AI policy core: the hold model's cone runs on the production root" >>"${LOG}"; RC=0
        else
        run "${BIN}/oca_cone" forecast --model "${JOB%%_*}" --core "${CORE:-public}" "$@"; RC=$?
        fi ;;
    tam_cone_fit|fam_cone_fit)
        run "${BIN}/oca_cone" fit --model "${JOB%%_*}" "$@"; RC=$? ;;
    db_import)
        # yesterday's feeds into the object databases (each database day once) and their text exports
        Y=$(TZ=America/New_York date -d yesterday +%F)
        for DB in cip learn news news_learn forecast realtime journal settings; do
            [ -f "${OCAvar}/oca_db/${DB}/${Y}.jsonl" ] || continue
            run "${BIN}/oca_db" --database "${DB}" --day "${Y}" --import-feed && run "${BIN}/oca_db" --database "${DB}" --day "${Y}" --export || RC=1
        done ;;
    market_import)
        # yesterday's OCA day from the bar cache into the market database (once; an existing day is kept)
        Y=$(TZ=America/New_York date -d yesterday +%F)
        Y_DIR="${OCAdb}/market/oodb/${Y:0:4}/${Y:5:2}/${Y:8:2}"
        if [ ! -e "${Y_DIR}/objects.gxd" ] && [ -d "${OCAvar}/oca_market/candles/ONE_HOUR/${Y}" ]; then
            run "${BIN}/oca_market_db" --day "${Y}" --import-cache && run "${BIN}/oca_market_db" --day "${Y}" --export || RC=1
        fi ;;
    validate)
        # yesterday's list replayed, then the journal's missed winners of that day (both books)
        run "${BIN}/oca_cip_validate" "$@"; RC=$?
        Y=$(TZ=America/New_York date -d yesterday +%F)
        run "${BIN}/oca_loss_review" --day "${Y}" --mode "${MODE}" || RC=1      # finishes the open after-exit windows
        run "${BIN}/oca_feed" journal --day "${Y}" --mode "${MODE}" --core "${CORE:-public}" || RC=1
        run "${BIN}/oca_feed" journal --day "${Y}" --mode virtual_futures --core "${CORE:-public}" || RC=1 ;;
    tam|fam)
        if [ -n "${CORE}" ] && [ -e "${OCAetc}/agent_policy.on" ]; then
            # an AI policy core (11/27, cpp/oca_cores/agent.h hold_plan): its agent names its own holds from the
            # production model's picks, candidates and plans, then its hold trader follows them on virtual_<model>
            command -v claude >/dev/null 2>&1 || PATH="${PATH}:${HOME}/.local/bin"
            run "${BIN}/oca_cores" agent --core "${CORE}" --point hold_plan --model "${JOB}"; RC=$?
            [ ${RC} -eq 1 ] && RC=0       # a refused plan keeps the earlier plans; the trader still follows them
        else
        run "${BIN}/oca_hold" "${JOB}" "$@"; RC=$?
        fi
        if [ ${RC} -eq 0 ] || [ ${RC} -eq 2 ]; then      # the plans followed on the model's virtual account
            run "${BIN}/oca_trader" hold --model "${JOB}" || RC=1
        fi ;;
    trader)
        [ $# -ge 1 ] || set -- cycle
        run "${BIN}/oca_trader" "$@" --mode "${MODE}"; RC=$? ;;
    shorts)
        [ $# -ge 1 ] || set -- cycle
        run "${BIN}/oca_shorts" "$@"; RC=$? ;;
    archive)
        # gzip the week-old run history, delete the job logs older than two weeks (automate/oca_archive.sh)
        run "${HERE}/oca_archive.sh" --apply; RC=$? ;;
    hourly_report)
        # the hourly CIP report (email + push): today's validation so far runs in a scratch root
        # ($OCAproc/hourly_report/root: links to the live folders, its own copy of screeners/cip/validation), so the
        # live validation files and the confidence the trader reads change only at the nightly validate
        if [ -n "${CORE}" ]; then echo "hourly_report: production root only" >>"${LOG}"; RC=0
        else
            HR="${OCAproc}/hourly_report"; R="${HR}/root"
            rm -rf "${R}" && mkdir -p "${R}/screeners/cip" || exit 1
            for d in "${OCA_DATA}"/*; do b=${d##*/}; [ "${b}" = screeners ] || ln -s "${d}" "${R}/${b}"; done
            for d in "${OCA_DATA}"/screeners/*; do b=${d##*/}; [ "${b}" = cip ] || ln -s "${d}" "${R}/screeners/${b}"; done
            for d in "${OCA_DATA}"/screeners/cip/*; do b=${d##*/}; case ${b} in validation|css) ;; *) ln -s "${d}" "${R}/screeners/cip/${b}" ;; esac; done
            cp -a "${OCA_DATA}/screeners/cip/validation" "${OCA_DATA}/screeners/cip/css" "${R}/screeners/cip/" 2>/dev/null
            OCA_DATA="${R}" OCAdata="${R}" OCAscreeners="${R}/screeners" run "${BIN}/oca_cip_validate" "$(TZ=America/New_York date +%F)"
            # status takes the trader's lock for a moment: try again while a cycle holds it
            for i in 1 2 3 4 5 6 7 8 9 10; do
                "${BIN}/oca_trader" status --mode virtual > "${HR}/status_virtual.json" 2>>"${LOG}"
                head -c1 "${HR}/status_virtual.json" | grep -q '{' && break
                sleep 3
            done
            run "${BIN}/oca_hourly_report" --status "${HR}/status_virtual.json" --validation "${R}/screeners/cip/validation" --send; RC=$?
        fi ;;
    pl_report)
        # the daily P/L report by core and book (12/21/2026, personal: profitability first): every core's realized P/L net
        # of fees for the day and since 12/08, mailed and pushed; production root only (it reads every core)
        if [ -n "${CORE}" ]; then echo "pl_report: production root only" >>"${LOG}"; RC=0
        else run python3 "${HERE}/oca_pl_report.py" --send "$@"; RC=$?; fi ;;
    check)
        run "${BIN}/oca_ops" check "$@"; RC=$?
        # oca_ops check: 1 = warnings only, a good run (its FAIL lines are oca_alert_watch's readiness alert); 2 = FAIL
        [ ${RC} -eq 1 ] && RC=0
        run "${BIN}/oca_feed" settings >/dev/null || true
        # the readiness and news database alerts (email, text, push), production root only (a core's check sends none)
        [ -z "${CORE}" ] && { run "${BIN}/oca_alert_watch" --alert || true; } ;;
    regression_fit)
        run "${BIN}/oca_regression" fit cip "$@" && run "${BIN}/oca_regression" fit trader --mode "${MODE}"; RC=$? ;;
    news)
        run "${BIN}/oca_news" fetch && run "${BIN}/oca_news" learn && run "${BIN}/oca_news" feed; RC=$? ;;
    osa_news)
        run "${HERE}/oca_osa_news.sh" "$@"; RC=$? ;;
    scoreboard)
        # the nightly core scoreboard (oca_cores scoreboard: var/oca_scoreboard/scoreboard.json; --books adds every book
        # marked to market, books.json, as a second line); its summary lines go out as email + push (production root only)
        OUT=$("${BIN}/oca_cores" scoreboard --books 2>>"${LOG}"); RC=$?
        echo "${OUT}" >>"${LOG}"
        if [ "${RC}" = 0 ] && [ -z "${CORE}" ] && [ -n "${OUT}" ]; then
            echo "${OUT}" | "${HERE}/oca_alert.sh" --no-sms "OCA core scoreboard" >>"${LOG}" 2>&1 || true
        fi ;;
    site_export)
        # the ocacore.com site export (12/04/2026, claude_code_docs OCA_OCACORE_SITE_EXPORT_HANDOFF_20261204.md): the
        # public cores' results for the home page strip and the /crypto/ cores panel; read only but ocacore/
        if [ -n "${CORE}" ]; then
            echo "site_export is for the production root only (core ${CORE}): nothing to do" >>"${LOG}"; RC=0
        else
            run "${BIN}/oca_cores" site --data "${OCA_DATA}"; RC=$?
        fi ;;
    breaking)
        # every 5 min (owner 11/23: "The news should be reviewed at all times looking for breaking stories"): fetch,
        # then var/oca_news/breaking.json; the new bearish coin / Coinbase status headlines go out as email + push
        # (production root only)
        run "${BIN}/oca_news" fetch; RC=$?
        OUT=$("${BIN}/oca_news" breaking 2>>"${LOG}") || RC=1
        echo "${OUT}" >>"${LOG}"
        ALERTS=$(grep '^ALERT ' <<<"${OUT}" | sed 's/^ALERT //')
        if [ -n "${ALERTS}" ] && [ -z "${CORE}" ]; then
            echo "${ALERTS}" | "${HERE}/oca_alert.sh" --no-sms "OCA breaking news" >>"${LOG}" 2>&1 || true
        fi ;;
    patterns)
        run "${BIN}/oca_patterns" study "$@"; RC=$? ;;
    trader_cycle)
        run "${BIN}/oca_trader" cycle --mode "${MODE}"; RC=$?
        case "${MODE}" in
            live|live_preview) live_alerts ;;
            *) # the trader page (review P2, personal 12/05): when the book changed (a ledger event other than cycle_ok / goal, both written every cycle;
               # account.json's content: the trader rewrites it every cycle, a kill switch file) or every OCA_TRADER_REPORT_SEC (300) s; it was every minute
               REP_DAY=$(TZ=America/New_York date +%F); REP_DIR="${OCAtrading}/coinbase/${MODE}"
               REP_SIG="$(grep -vcE '"event": "(cycle_ok|goal)"' "${REP_DIR}/${REP_DAY}.jsonl" 2>/dev/null) $(md5sum < "${REP_DIR}/account.json" 2>/dev/null | cut -c1-32) $(stat -c %Y "${OCAtrading}/KILL" "${OCAtrading}/KILL_live" 2>/dev/null | tr '\n' ' ')"
               REP_STATE="${OCAproc}/.trader_report_${MODE}"
               REP_LAST=$(cat "${REP_STATE}" 2>/dev/null)
               REP_AGE=$(( $(date +%s) - $(stat -c %Y "${REP_STATE}" 2>/dev/null || echo 0) ))
               if [ "${REP_SIG}" != "${REP_LAST}" ] || [ ${REP_AGE} -ge "${OCA_TRADER_REPORT_SEC:-300}" ]; then
                   run "${BIN}/oca_trader" report --mode "${MODE}" >/dev/null && printf '%s' "${REP_SIG}" > "${REP_STATE}" || true
               fi ;;
        esac ;;
    shorts_cycle)
        run "${BIN}/oca_shorts" cycle; RC=$? ;;
    winter_cycle)
        # the winter book (12/08): trend shorts + flush longs on the perpetual coins, virtual perps (cpp/bin/oca_winter)
        run "${BIN}/oca_winter" cycle; RC=$? ;;
    winter)
        [ $# -ge 1 ] || set -- status
        run "${BIN}/oca_winter" "$@"; RC=$? ;;
    shorts_scan)
        # the CIP analysis of every coin with a Coinbase futures contract -> screeners/cip/reports/cip_futures_candidates.csv
        run "${BIN}/oca_shorts" scan; RC=$? ;;
    flatten)
        # the 23:55 flatten of the trader and the shorts, then the day's ledgers into the learn and journal feeds
        D=$(TZ=America/New_York date +%F)
        run "${BIN}/oca_trader" flatten --mode "${MODE}"; RC=$?
        if [ "${MODE}" = "live_preview" ] || [ "${MODE}" = "live" ]; then
            live_alerts
            # a live unit: its own ledger only (the shorts and the virtual book are the virtual unit's flatten)
            run "${BIN}/oca_feed" learn --day "${D}" --mode "${MODE}" --core "${CORE:-public}" || RC=1
            run "${BIN}/oca_feed" journal --day "${D}" --mode "${MODE}" --core "${CORE:-public}" || RC=1
        else
        run "${BIN}/oca_feed" learn --day "${D}" --mode "${MODE}" --core "${CORE:-public}" || RC=1
        run "${BIN}/oca_shorts" flatten || RC=1
        run "${BIN}/oca_feed" learn --day "${D}" --mode virtual_futures --core "${CORE:-public}" || RC=1
        run "${BIN}/oca_loss_review" --day "${D}" --mode "${MODE}" || RC=1      # every loss of both books, then the journal
        run "${BIN}/oca_feed" journal --day "${D}" --mode "${MODE}" --core "${CORE:-public}" || RC=1
        run "${BIN}/oca_feed" journal --day "${D}" --mode virtual_futures --core "${CORE:-public}" || RC=1
        run "${BIN}/oca_trader" report --mode "${MODE}" || RC=1
        # an ai_trader core's nightly review (11/25, cpp/oca_cores/agent.h nightly_tune: proposals, applied inside
        # ranges only with etc/agent_self_tune.on, and shared lessons): once a day, detached so the flatten job ends
        # within its time limit; "off" or "skipped" for every other core
        if [ -n "${CORE}" ]; then
            command -v claude >/dev/null 2>&1 || PATH="${PATH}:${HOME}/.local/bin"
            echo "+ ${BIN}/oca_cores agent --core ${CORE} --point nightly_tune --due (detached: ${OCAlogs}/agent_tune_${STAMP}.log)" >>"${LOG}"
            setsid nohup nice -n 10 "${BIN}/oca_cores" agent --core "${CORE}" --point nightly_tune --due \
                >"${OCAlogs}/agent_tune_${STAMP}.log" 2>&1 < /dev/null 9>&- &
        fi
        fi ;;
    *)
        echo "unknown job ${JOB}" | tee -a "${LOG}"; exit 64 ;;
esac
{ [ ${RC} -eq 0 ] || [ ${RC} -eq 2 ]; } && [ "${JOB}" != "check" ] && stamp
[ "${JOB}" = "check" ] && [ ${RC} -le 1 ] && stamp
# the website uploads after a good run of the production core (automate/oca_upload.sh: only with OCA_UPLOAD=1 and the
# website/public.updaters flag naming oca_prod; otherwise logged as "would upload"). The update-time files go up only
# after their data, so the site never claims data that is not there.
uptime_file() {      # all_crypto/oca_<name>_last_update.txt: the time of this run, written then renamed
    mkdir -p "${OCAall_crypto}" && date +%s > "${OCAall_crypto}/.oca_${1}_last_update.txt.tmp" &&
        mv -f "${OCAall_crypto}/.oca_${1}_last_update.txt.tmp" "${OCAall_crypto}/oca_${1}_last_update.txt"
}
if [ -z "${CORE}" ] && { [ ${RC} -eq 0 ] || [ ${RC} -eq 2 ] || [ "${JOB}" = "check" ]; } && oca_data_gate "${JOB}_upload" write all_crypto > /dev/null; then
    OCAall_crypto=${OCAall_crypto:-${OCA_DATA}/all_crypto}
    . "${HERE}/oca_upload.sh"
    LOGFILE="${LOG}"
    case "${JOB}" in
        cip)
            uptime_file cip
            oca_site_upload public "${OCAscreeners}/cip" screeners --exclude=archive >/dev/null 2>&1 &&
                oca_site_upload public "${OCAall_crypto}/oca_cip_last_update.txt" all_crypto >/dev/null 2>&1 ;;
        tam|fam)
            uptime_file "${JOB}"
            UP=0
            oca_site_upload public "${OCAscreeners}/${JOB}" screeners --exclude=archive >/dev/null 2>&1 || UP=1
            for D in "${OCAprofiles}"/*/reports/"${JOB}"; do
                [ -d "${D}" ] || continue
                U=${D#"${OCAprofiles}"/}; U=${U%%/*}
                oca_site_upload public "${D}" "profiles/${U}/reports" >/dev/null 2>&1 || UP=1
            done
            [ ${UP} -eq 0 ] && oca_site_upload public "${OCAall_crypto}/oca_${JOB}_last_update.txt" all_crypto >/dev/null 2>&1 ;;
        trader_cycle|flatten)
            if [ "${MODE}" = "virtual" ] || [ "${MODE}" = "paper" ]; then     # live units have no page
            # the cycle runs every minute: the trader page goes up at most every 15 minutes (the web host refuses ssh
            # after ~80 connections an hour, OSA + OCA together), and always after the flatten
            LAST=$(cat "${OCAproc}/trader_upload.last" 2>/dev/null || echo 0)
            if [ -d "${OCAscreeners}/cip/trader" ] && { [ "${JOB}" = "flatten" ] || [ $(( $(date +%s) - ${LAST:-0} )) -ge 900 ]; }; then
                date +%s > "${OCAproc}/trader_upload.last"
                oca_site_upload public "${OCAscreeners}/cip/trader" screeners/cip >/dev/null 2>&1
                A="$(dirname "${OCAproc}")/./$(basename "${OCAproc}")/admin/oca_trader"     # the admin page's trader snapshot
                [ -d "${OCAproc}/admin/oca_trader" ] && oca_site_upload internal "${A}" . --relative --exclude="*.tmp" >/dev/null 2>&1
            fi
            fi ;;
        check)
            # the admin page's process check (internal site): the server gets proc/admin/oca_process_checking
            A="$(dirname "${OCAproc}")/./$(basename "${OCAproc}")/admin/oca_process_checking"
            [ -d "${OCAproc}/admin/oca_process_checking" ] && oca_site_upload internal "${A}" . --relative --exclude="*.tmp" >/dev/null 2>&1 ;;
        site_export)
            # just the one file (the server's ocacore/ folder holds nothing else; never --delete there). The cores
            # panel marks it stale after 45 minutes, so every run uploads (4 an hour on the shared ssh connection).
            [ -f "${OCA_DATA}/ocacore/oca_cores.json" ] &&
                oca_site_upload public "${OCA_DATA}/ocacore/oca_cores.json" ocacore >/dev/null 2>&1 ;;
        validate)
            uptime_file cip_validate
            [ -d "${OCAscreeners}/cip/validation" ] &&
                oca_site_upload public "${OCAscreeners}/cip/validation" screeners/cip --exclude=archive --exclude='*.jsonl' >/dev/null 2>&1 &&
                oca_site_upload public "${OCAall_crypto}/oca_cip_validate_last_update.txt" all_crypto >/dev/null 2>&1 ;;
    esac
fi
echo "${JOB} end rc=${RC} $(date '+%F %T %Z')" >>"${LOG}"
exit ${RC}
