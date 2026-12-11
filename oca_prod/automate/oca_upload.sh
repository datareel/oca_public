#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_upload.sh - the website uploads of oca_prod (open_crypto automate/oca_upload.sh's rsync over ssh, with its
# timeouts, retries, pause file, refusal hold and shared connection, unchanged), sourced by automate/oca_run.sh after
# a good run of cip, tam, fam, trader_cycle, flatten and validate.
#
#   oca_site_upload public|internal SRC DEST [rsync options]
#
# Two switches, both needed before anything connects to the server:
#   1. OCA_UPLOAD=1 (etc/oca.env or the environment). Unset or anything else: the upload is only logged ("upload
#      off: would upload SRC to DEST") and returns 0. The default is off: no session or test ever uploads.
#   2. The website flag: $OCA_DATA/website/<site>.updaters must name oca_prod (automate/oca_data_flags.sh
#      oca_site_gate; the templates in data/flags name open_crypto, the site updater until personal switches).
# Each upload that runs adds a line to $OCA_DATA/website/updates.log (oca_site_log).
#
# Settings (environment variables; the defaults are the current website, the same as open_crypto's):
#   OCA_UPLOAD_HOST      web.example.com     OCA_UPLOAD_PORT          2222
#   OCA_UPLOAD_DEST      /home/USER/oca_data    OCA_UPLOAD_KEY           (ssh default keys, else OSA_UPLOAD_KEY)
#   OCA_UPLOAD_RETRIES   4                           OCA_UPLOAD_WAIT          30 (seconds)
#   OCA_UPLOAD_IO_TIMEOUT 300                        OCA_UPLOAD_MAX_TIME      1800 (seconds per attempt)
#   OCA_UPLOAD_CONNECT_TIMEOUT 30                    OCA_UPLOAD_OFF_FILE      $OCAvar/oca_upload.off (pause all)
#   OCA_UPLOAD_REFUSED_FILE / _HOLD (600 s), OCA_UPLOAD_MUX (1: one shared ssh connection, OSA's socket folder)

OCA_UPLOAD_HOST=${OCA_UPLOAD_HOST:-web.example.com}
OCA_UPLOAD_PORT=${OCA_UPLOAD_PORT:-2222}
OCA_UPLOAD_DEST=${OCA_UPLOAD_DEST:-/home/USER/oca_data}
OCA_UPLOAD_RETRIES=${OCA_UPLOAD_RETRIES:-4}
OCA_UPLOAD_WAIT=${OCA_UPLOAD_WAIT:-30}
OCA_UPLOAD_IO_TIMEOUT=${OCA_UPLOAD_IO_TIMEOUT:-300}
OCA_UPLOAD_MAX_TIME=${OCA_UPLOAD_MAX_TIME:-1800}
OCA_UPLOAD_CONNECT_TIMEOUT=${OCA_UPLOAD_CONNECT_TIMEOUT:-30}
OCA_UPLOAD_OFF_FILE=${OCA_UPLOAD_OFF_FILE:-${OCAvar:-${HOME}/oca_data/var}/oca_upload.off}
OCA_UPLOAD_REFUSED_FILE=${OCA_UPLOAD_REFUSED_FILE:-${OCAvar:-${HOME}/oca_data/var}/oca_upload.refused}
OCA_UPLOAD_REFUSED_HOLD=${OCA_UPLOAD_REFUSED_HOLD:-600}
OCA_UPLOAD_MUX=${OCA_UPLOAD_MUX:-1}
OCA_UPLOAD_MUX_PERSIST=${OCA_UPLOAD_MUX_PERSIST:-600}
# The OSA upload key works for the same server: reuse it when no OCA key is set
OCA_UPLOAD_KEY=${OCA_UPLOAD_KEY:-${OSA_UPLOAD_KEY:-}}

function oca_upload_log {
    if [ -n "${LOGFILE:-}" ]; then
        echo "$@" | tee -a ${LOGFILE:-}
    else
        echo "$@"
    fi
}

function oca_upload {
    local SRC="${1}"
    local SUBDIR="${2:-.}"
    shift $(( $# < 2 ? $# : 2 ))
    if [ ! -e "${SRC}" ]; then
        oca_upload_log "ERROR - Upload source does not exist: ${SRC}"
        return 1
    fi
    if [ -e "${OCA_UPLOAD_OFF_FILE}" ]; then
        oca_upload_log "Upload paused (${OCA_UPLOAD_OFF_FILE} exists): not uploading ${SRC}"
        return 0
    fi
    if [ -f "${OCA_UPLOAD_REFUSED_FILE}" ]; then
        local REFUSED_AT NOW_S
        REFUSED_AT=$(head -c 20 "${OCA_UPLOAD_REFUSED_FILE}" 2> /dev/null | tr -cd '0-9')
        NOW_S=$(date +%s)
        if [ -n "${REFUSED_AT}" ] && [ $(( NOW_S - REFUSED_AT )) -lt ${OCA_UPLOAD_REFUSED_HOLD} ]; then
            oca_upload_log "WARNING - Upload held: ${OCA_UPLOAD_HOST} refused ssh $(( NOW_S - REFUSED_AT ))s ago (hold ${OCA_UPLOAD_REFUSED_HOLD}s, ${OCA_UPLOAD_REFUSED_FILE}): not uploading ${SRC}"
            return 255
        fi
    fi

    # With the encrypted secrets set up (automate/drsecrets.sh), an ssh-agent in RAM holds the
    # upload key and OCA_UPLOAD_KEY names its .pub file; otherwise the key file as before
    if [ -f "${DRSECRETS_DIR:-${HOME}/.drsecrets}/upload_key.enc" ]; then
        source "${DRSECRETS_SH:-$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)/drsecrets.sh}" upload || oca_upload_log "WARNING - drsecrets: the upload key is not loaded"
    fi
    local SSH="ssh -p ${OCA_UPLOAD_PORT} -o BatchMode=yes -o ConnectTimeout=${OCA_UPLOAD_CONNECT_TIMEOUT}"
    SSH="${SSH} -o ServerAliveInterval=15 -o ServerAliveCountMax=4"
    if [ -n "${OCA_UPLOAD_KEY}" ]; then
        SSH="${SSH} -i ${OCA_UPLOAD_KEY} -o IdentitiesOnly=yes"
    fi
    if [ "${OCA_UPLOAD_MUX}" == "1" ]; then     # one shared connection (a race to start it falls back to its own)
        # The socket path must fit a Unix socket name (108 bytes, and ssh adds ".<16 random>" while it starts the
        # master): a private folder with a short name, never under a long $HOME (OSA 11/10: ~/.ssh/osa_upload_cm_%C
        # was 125 bytes and every upload failed with "too long for Unix domain socket").
        local CM_DIR=${OCA_UPLOAD_MUX_DIR:-/tmp/osa_cm_$(id -u)}
        if mkdir -p -m 700 "${CM_DIR}" 2> /dev/null && [ -O "${CM_DIR}" ] && [ ! -L "${CM_DIR}" ] &&
                [ $(( ${#CM_DIR} + 1 + 40 + 17 )) -le 100 ]; then
            chmod 700 "${CM_DIR}"
            SSH="${SSH} -o ControlMaster=auto -o ControlPath=${CM_DIR}/%C -o ControlPersist=${OCA_UPLOAD_MUX_PERSIST}"
        else
            oca_upload_log "WARNING - no usable folder for the shared ssh connection (${CM_DIR}): one connection per upload"
        fi
    fi
    local OUT
    OUT=$(mktemp "${TMPDIR:-/tmp}/oca_upload.XXXXXX") || OUT=/dev/null
    # A time limit for each whole attempt, when the timeout command (GNU coreutils) is installed
    local LIMIT=""
    if command -v timeout > /dev/null 2>&1; then
        LIMIT="timeout --kill-after=30 ${OCA_UPLOAD_MAX_TIME}"
    fi
    local DEST="${OCA_UPLOAD_HOST}:${OCA_UPLOAD_DEST}/."
    if [ "${SUBDIR}" != "." ]; then
        DEST="${OCA_UPLOAD_HOST}:${OCA_UPLOAD_DEST}/${SUBDIR}/."
    fi
    # OCA's folders are new on the server: create the destination on the first upload
    local RPATH="mkdir -p ${OCA_UPLOAD_DEST}/${SUBDIR} && rsync"

    local ATTEMPT=1
    local TRIES=$((OCA_UPLOAD_RETRIES + 1))
    local WAIT=${OCA_UPLOAD_WAIT}
    local RC=0
    while true; do
        oca_upload_log "Uploading ${SRC} to ${DEST} (attempt ${ATTEMPT} of ${TRIES})"
        if [ -n "${LOGFILE:-}" ]; then
            ${LIMIT} rsync -a --force --stats --sparse --partial --timeout=${OCA_UPLOAD_IO_TIMEOUT} \
                --exclude="*~" --exclude=".*.tmp" --rsync-path="${RPATH}" "$@" -e "${SSH}" "${SRC}" "${DEST}" 2>&1 | tee ${OUT} | tee -a ${LOGFILE:-}
            RC=${PIPESTATUS[0]}
        else
            ${LIMIT} rsync -a --force --stats --sparse --partial --timeout=${OCA_UPLOAD_IO_TIMEOUT} \
                --exclude="*~" --exclude=".*.tmp" --rsync-path="${RPATH}" "$@" -e "${SSH}" "${SRC}" "${DEST}" 2>&1 | tee ${OUT}
            RC=${PIPESTATUS[0]}
        fi
        case ${RC} in
            0)
                rm -f "${OUT/#\/dev\/null/}"
                oca_upload_log "Upload of ${SRC} complete"
                return 0
                ;;
            24)
                rm -f "${OUT/#\/dev\/null/}"
                oca_upload_log "WARNING - Some files of ${SRC} were replaced during the upload (rsync exit 24); the rest was uploaded"
                return 0
                ;;
            1|2|4)
                rm -f "${OUT/#\/dev\/null/}"
                oca_upload_log "ERROR - Upload of ${SRC} failed with rsync exit code ${RC} (bad options or protocol), not retrying"
                return ${RC}
                ;;
        esac
        case ${RC} in
            124|137) oca_upload_log "WARNING - Upload attempt ${ATTEMPT} took longer than ${OCA_UPLOAD_MAX_TIME}s and was stopped" ;;
            30)      oca_upload_log "WARNING - Upload attempt ${ATTEMPT} timed out: no data for ${OCA_UPLOAD_IO_TIMEOUT}s (rsync exit 30)" ;;
            255)     oca_upload_log "WARNING - Upload attempt ${ATTEMPT}: the ssh connection failed or dropped (exit 255); ssh's own message is above" ;;
            *)       oca_upload_log "WARNING - Upload attempt ${ATTEMPT} failed with rsync exit code ${RC}" ;;
        esac
        if [ ${RC} -eq 255 ] && grep -q "Connection refused" "${OUT}" 2> /dev/null; then
            mkdir -p "$(dirname "${OCA_UPLOAD_REFUSED_FILE}")" 2> /dev/null
            date +%s > "${OCA_UPLOAD_REFUSED_FILE}" 2> /dev/null
            rm -f "${OUT/#\/dev\/null/}"
            oca_upload_log "ERROR - ${OCA_UPLOAD_HOST} refused the ssh connection (its firewall?): no retry; uploads hold for ${OCA_UPLOAD_REFUSED_HOLD}s (rm ${OCA_UPLOAD_REFUSED_FILE} to retry sooner)"
            return ${RC}
        fi
        if [ ${ATTEMPT} -ge ${TRIES} ]; then
            rm -f "${OUT/#\/dev\/null/}"
            oca_upload_log "ERROR - Upload of ${SRC} failed after ${TRIES} attempts (last rsync exit code ${RC})"
            if [ ${RC} -eq 255 ]; then
                oca_upload_log "ERROR - ssh failed every time. From cron this is usually the ssh key: set OCA_UPLOAD_KEY, or check the host key is in ~/.ssh/known_hosts"
            fi
            return ${RC}
        fi
        oca_upload_log "Retrying in ${WAIT}s"
        sleep ${WAIT}
        WAIT=$((WAIT * 2))
        ATTEMPT=$((ATTEMPT + 1))
    done
}


# oca_site_upload SITE SRC DEST [rsync options]: the gate, the switch, the upload, the log line
function oca_site_upload {
    local SITE=$1 SRC=$2 DEST=$3
    shift 3
    oca_site_gate "${SITE}" "${SRC}" "${DEST}" > /dev/null || { oca_upload_log "INFO - ${SITE} site: oca_prod is not an updater (website/${SITE}.updaters): ${SRC} not uploaded"; return 0; }
    if [ "${OCA_UPLOAD:-0}" != "1" ]; then
        oca_upload_log "INFO - upload off (OCA_UPLOAD is not 1): would upload ${SRC} to ${DEST} $*"
        return 0
    fi
    local RC
    oca_upload "${SRC}" "${DEST}" "$@"
    RC=$?
    oca_site_log "${SITE}" "${SRC}" "${DEST}" "${RC}"
    return ${RC}
}
