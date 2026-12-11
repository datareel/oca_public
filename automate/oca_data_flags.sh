#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_data_flags.sh - who downloads the primary data, who writes which oca_data folder, and who updates the public and
# the internal websites (owner 11/19: OSA's flag files, osa_prod automate/osa_data_flags.sh and osa_upload.sh, for OCA;
# oca_public reads the same flags). Sourced by automate/oca_run.sh (and the upload script when the pages are ported).
#
# In the main data root ($OCA_CORE_MAIN_DATA or $OCA_DATA, ~/oca_data):
#   flags/primary_download    the ONE repo that runs the primary data download (Coinbase / Kraken / CoinGecko market
#                             data, the news providers): oca_prod or oca_public, never both (the first name counts)
#   flags/writers/<folder>    the repos that may write that top-level oca_data folder (screeners, trading, var, db ...)
#   flags/data_updates.log    a line when a job's answer changes: time, repo, job, what, result, why
#   website/public.updaters   the repos that may update the PUBLIC website (the open OCA pages and their data)
#   website/internal.updaters the repos that may update the INTERNAL website (the admin pages)
#   website/updates.log       one line per upload: time, repo, site, source, server folder, result
# A file holds repo names (oca_prod, oca_public, open_crypto); # starts a comment. No flag file = allowed (logged as
# "no flag"). A repo not named: the job or upload does not run (exit 0, logged). Editing a flag applies to the next
# job start; nothing restarts. Templates: data/flags/ in this repo (copied by hand, never by a script).
#
#   source automate/oca_data_flags.sh
#   oca_data_gate JOB download           may this repo run the primary download?
#   oca_data_gate JOB write FOLDER ...   may this repo write these folders?
#   oca_site_gate public|internal SRC DEST   may this repo update that website? (logs the decision)
#   (0 = go, 1 = not this repo's job; the reason on stdout)
function oca_main_root {
    echo "${OCA_CORE_MAIN_DATA:-${OCA_DATA:-${OCAdata:-${HOME}/oca_data}}}"
}
function oca_flags_dir {
    echo "${OCA_FLAGS_DIR:-$(oca_main_root)/flags}"
}
function oca_site_dir {
    echo "${OCA_SITE_FLAGS_DIR:-$(oca_main_root)/website}"
}
function oca_repo_name {
    if [ -n "${OCA_DATA_UPDATER:-}" ]; then echo "${OCA_DATA_UPDATER}"; return; fi
    local R
    R=$(basename "$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)")
    case "${R}" in
        oca_prod*) echo oca_prod ;;
        oca_public*) echo oca_public ;;
        open_crypto*) echo open_crypto ;;
        *) echo "${R}" ;;
    esac
}
function _oca_flag_names {
    grep -v '^#' "$1" 2> /dev/null | tr ',\t' '  ' | tr -s ' \n' ' '
}
function oca_data_gate {
    local JOB=$1 KIND=$2
    shift 2
    local DIR WHO RES="go" WHY="" f NAMES a
    DIR=$(oca_flags_dir)
    WHO=$(oca_repo_name)
    if [ "${KIND}" == "download" ]; then
        f="${DIR}/primary_download"
        if [ -f "${f}" ]; then
            NAMES=$(_oca_flag_names "${f}")
            read -r NAMES _ <<< "${NAMES}"
            [ "${NAMES}" == "${WHO}" ] || { RES="skipped"; WHY="primary download is ${NAMES:-none} (${f})"; }
        else
            WHY="no flag"
        fi
    else
        for a in "$@"; do
            f="${DIR}/writers/${a}"
            if [ -f "${f}" ]; then
                NAMES=$(_oca_flag_names "${f}")
                if [[ " ${NAMES} " != *" ${WHO} "* ]]; then RES="skipped"; WHY="${a} is written by ${NAMES:-none} (${f})"; break; fi
            else
                WHY="${WHY:+${WHY}, }no flag for ${a}"
            fi
        done
    fi
    # logged when the answer for this repo and job changes (the managers start jobs every minute)
    local KEY="${DIR}/.state/${WHO}_${JOB}_${KIND}" NOW="${RES} ${WHY}"
    if [ -d "${DIR}" ] && mkdir -p "${DIR}/.state" 2> /dev/null && [ "$(cat "${KEY}" 2> /dev/null)" != "${NOW}" ]; then
        printf '%s\n' "${NOW}" > "${KEY}"
        printf '%s %s %s %s %s %s\n' "$(date '+%Y-%m-%dT%H:%M:%S')" "${WHO}" "${JOB}" "${KIND}${*:+:$*}" "${RES}" "${WHY}" \
            >> "${DIR}/data_updates.log"
    fi
    if [ "${RES}" != "go" ]; then
        echo "INFO - ${JOB}: not run by ${WHO}: ${WHY}"
        return 1
    fi
    return 0
}
function oca_site_gate {
    local SITE=${1:-public} SRC=${2:-} DEST=${3:-.}
    [ "${SITE}" == "internal" ] || SITE=public
    local DIR WHO FLAG ALLOWED
    DIR=$(oca_site_dir)
    WHO=$(oca_repo_name)
    FLAG="${DIR}/${SITE}.updaters"
    if [ -f "${FLAG}" ]; then
        ALLOWED=$(_oca_flag_names "${FLAG}")
        if [[ " ${ALLOWED} " != *" ${WHO} "* ]]; then
            echo "INFO - upload skipped: ${WHO} is not a ${SITE} site updater (${FLAG}: ${ALLOWED:-none}): ${SRC}"
            printf '%s %s %s %s %s skipped\n' "$(date '+%Y-%m-%dT%H:%M:%S')" "${WHO}" "${SITE}" "${SRC}" "${DEST}" >> "${DIR}/updates.log"
            return 1
        fi
    fi
    return 0
}
# oca_site_log SITE SRC DEST RC: the line an upload writes after it ran
function oca_site_log {
    local DIR WHO FLAG
    DIR=$(oca_site_dir)
    WHO=$(oca_repo_name)
    FLAG="${DIR}/${1}.updaters"
    [ -d "${DIR}" ] || return 0
    printf '%s %s %s %s %s rc=%s (%s)\n' "$(date '+%Y-%m-%dT%H:%M:%S')" "${WHO}" "${1}" "${2}" "${3:-.}" "${4}" \
        "$([ -f "${FLAG}" ] && echo flag || echo 'no flag')" >> "${DIR}/updates.log"
}
