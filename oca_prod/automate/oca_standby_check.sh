#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_standby_check.sh - the readiness check of the drtrade DRCM pair (primary-host + the standby: aws1 until 12/01/2026, now backup-host backup-host): could the standby node
# take OCA over right now, and is the active node fit to hand it over? One PASS / WARN / FAIL line per check.
# personal 11/29: "AWS should be ready to take over for the workstation at any time 100% of the time".
#
#   automate/oca_standby_check.sh [--no-alert] [--no-wait] [--report]
#
# Runs hourly on both nodes (automate/oca_prod.crontab, ungated, :30). The role comes from DRCM: the cluster has
# failed over (utils/fs_has_failedover.sh TRUE) = the backup node is active and the primary is the standby; else
# the primary is active. Both roles run every check below that applies to them:
#   match     cpp/bin sha256, the oca_prod HEAD, the /etc/drcm OCA files, the failover crontab and drtrade_fs_sync,
#             and every file of automate/oca_config_sync.manifest (the secrets database pair, key files, alert
#             settings, learned fits; its "never" lines are node-specific and left out), against the other node.
#             The secrets database pair is expected to differ (the standby copy has no live API keys, personal 12/06).
#             Each node writes $OCA_DATA/var/standby_check/manifest.<host> and copies it to the same folder on the
#             other node (rsync: the one form the workstation's drcm_sync_gate.sh allows), waits 5 minutes for the
#             other node's run, then compares. A missing file on either side shows as its name in the FAIL.
#   git       the /etc/drcm site files against claude_code_docs drtrade_drcm_site (compare.sh), when present
#   data      standby: the newest file of the synced trees (oca_data minus what oca_sync_list.sh keeps node local)
#             is at most 15 minutes behind the active node's (from its manifest) and at most 20 minutes old;
#             the replicated databases (the copy hub folder) changed in the last hour. Active: its own newest file
#             is under 15 minutes old (the jobs run). Both: the newest db/*/export day is yesterday or today.
#             While failed over the primary gets no data until the failback (by design): its data lines are WARN.
#   takeover  standby only: what the takeover needs on this node: the failover crontab template, drtrade_fs_sync,
#             the osaoca resource in cm.cfg, drsecrets opens (database present, not locked), the upload key;
#             on the backup node also the copy hub's cron line
#   active    active only: every OCA manager of oca_ha.sh status runs
#   dirs      /var/lib/drcm and /var/log/drcm are root:drcm 2775 (the failback sync flags and sync logs)
#   cm_stat   drcm_server --client --command=cm_stat works as this user (a drcm group member)
#   peer      ssh to the other node as the DRCM sync does: true, and ls of its failback sync flags
#   mail      ~/.msmtprc present (the alert email; its password comes from the EPDB at send time)
# Alerts (automate/oca_alert.sh --no-sms, email + push): each FAIL once per 6 hours (the same check and text, digits
# ignored); --report (cron: the 06 ET run) also sends the whole report. Log: $OCA_DATA/logs/standby_check_<date>.log.
# Read-only, except its own files in $OCA_DATA/var/standby_check. Exit 0 all PASS, 1 WARN only, 2 one or more FAIL.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh"
ALERT=1; WAIT=300; REPORT=0
for a in "$@"; do
    case "$a" in
        --no-alert) ALERT=0 ;;
        --no-wait)  WAIT=0 ;;
        --report)   REPORT=1 ;;
        *) echo "usage: $(basename "$0") [--no-alert] [--no-wait] [--report]"; exit 64 ;;
    esac
done
CFG=${CFGFILE:-${OCA_DRCM_ETC}/my_cluster_conf/my_cluster_info.sh}
[ -r "${CFG}" ] && . "${CFG}" > /dev/null 2>&1
host=$(hostname -s)
DIR="${OCA_DATA}/var/standby_check"
LOG="${OCA_DATA}/logs/standby_check_$(date +%Y%m%d).log"
mkdir -p "${DIR}/alerted" "${OCA_DATA}/logs"
SSHC="${SSH:-ssh} ${DRCM_SSH_OPTS:-} -n -o BatchMode=yes -o ConnectTimeout=15"
case "${host}" in
    "${PRIMARY_FILESYSTEMS_HOST:-none}") me=primary; peer=${BACKUP_FILESYSTEMS_IP:-}; peer_host=${BACKUP_FILESYSTEMS_HOST:-} ;;
    "${BACKUP_FILESYSTEMS_HOST:-none}")  me=backup;  peer=${PRIMARY_FILESYSTEMS_IP:-}; peer_host=${PRIMARY_FILESYSTEMS_HOST:-} ;;
    *) me=none; peer=""; peer_host="" ;;
esac
failed_over=$(timeout 30 "${OCA_DRCM_ETC}/utils/fs_has_failedover.sh" 2> /dev/null)
if [ "${failed_over}" = TRUE ]; then active=backup; else active=primary; fi
[ "${me}" = "${active}" ] && role=active || role=standby
FAILS=0; WARNS=0; OUT=""
line() {        # $1 PASS|WARN|FAIL, $2 check, $3 text
    OUT+=$(printf '%-4s  %-8s %s' "$1" "$2" "$3")$'\n'
    case "$1" in FAIL) FAILS=$((FAILS + 1)) ;; WARN) WARNS=$((WARNS + 1)) ;; esac
}
# while failed over the primary is a standby that gets no data until the failback: its data lines are WARN
datafail() { [ "${role}" = standby ] && [ "${me}" = primary ] && [ "${active}" = backup ] && echo WARN || echo FAIL; }

# The newest file of the synced trees (epoch): oca_data minus what oca_sync_list.sh keeps node local
newest_synced() {
    ( cd "${OCA_DATA}" && find . \( -path ./var -o -path ./proc -o -path './cores/*/var' -o -path './cores/*/proc' \
        -o -path ./db/objrepl -o -path './db/*/oodb' -o -path './db/*/oodb_*' \) -prune -o -type f ! -name '*.lock' \
        ! -name '.*.lock' ! -name '*.tmp*' -printf '%T@\n' 2> /dev/null | sort -n | tail -1 | cut -d. -f1 )
}
NEWEST=$(newest_synced); NEWEST=${NEWEST:-0}

# --- the manifest: "name sha256" lines (the host's own cluster info file is node.sh on both nodes), then meta lines ---
manifest() {
    local f p l kind rest
    ( cd "${OCA_HOME}/cpp/bin" && find . -maxdepth 1 -type f -printf '%f\n' | sort | while read -r f; do
        echo "bin/${f} $(sha256sum < "${f}" | cut -d' ' -f1)"; done )
    echo "git/oca_prod $(git -C "${OCA_HOME}" rev-parse HEAD 2> /dev/null || echo none)"
    for f in my_cluster_conf/oca_sync_list.sh file_system_sync/failback_safe.sh file_system_sync/drcm_failback_merge.py \
             file_system_sync/sync_oca.sh file_system_sync/sync_file_system_include.sh resources/osa_oca_crontab.sh \
             crontabs/osa_oca_failover; do
        echo "etc/${f} $( [ -r "${OCA_DRCM_ETC}/${f}" ] && sha256sum < "${OCA_DRCM_ETC}/${f}" | cut -d' ' -f1 || echo missing)"
    done
    f=${OCA_DRCM_ETC}/my_cluster_info/${host}.sh
    echo "etc/my_cluster_info/node.sh $( [ -r "${f}" ] && sha256sum < "${f}" | cut -d' ' -f1 || echo missing)"
    f=${OCA_DRCM_CROND}/drtrade_fs_sync
    echo "cron/drtrade_fs_sync $( [ -r "${f}" ] && sha256sum < "${f}" | cut -d' ' -f1 || echo missing)"
    # the config sync manifest's files (globs expand here; "never" paths left out)
    local nevers=()
    while read -r kind rest; do [ "${kind}" = never ] && nevers+=("${rest}"); done < "${HERE}/oca_config_sync.manifest"
    while read -r kind rest; do
        case "${kind}" in file|pair) ;; *) continue ;; esac
        for p in ${rest}; do
            l=$( cd "${HOME}" && compgen -G "${p}" )
            [ -n "${l}" ] || { echo "cfg/${p} missing"; continue; }
            while read -r f; do
                for n in "${nevers[@]}"; do [[ "${f}" == ${n} ]] && continue 2; done
                echo "cfg/${f} $(sha256sum < "${HOME}/${f}" | cut -d' ' -f1)"
            done <<< "${l}"
        done
    done < "${HERE}/oca_config_sync.manifest"
}
{ manifest | LC_ALL=C sort; echo "@meta role=${role} active=${active} newest=${NEWEST} time=$(date +%s)"; } > "${DIR}/manifest.${host}.tmp" && \
    mv -f "${DIR}/manifest.${host}.tmp" "${DIR}/manifest.${host}"

pm="${DIR}/manifest.${peer_host}"
if [ -n "${peer}" ]; then
    ${SSHC} "${peer}" mkdir -p "${DIR}" > /dev/null 2>&1
    rsync -a -e "${SSH:-ssh} ${DRCM_SSH_OPTS:-} -o BatchMode=yes -o ConnectTimeout=15" \
        "${DIR}/manifest.${host}" "${peer}:${DIR}/." > /dev/null 2>&1 || line WARN match "cannot copy this node's manifest to ${peer}"
    sleep "${WAIT}"
    if [ ! -s "${pm}" ]; then
        line WARN match "no manifest from ${peer_host} yet (${pm})"
    else
        age=$(( $(date +%s) - $(stat -c %Y "${pm}") ))
        [ ${age} -gt 7200 ] && line WARN match "the ${peer_host} manifest is $((age / 60)) minutes old"
        d=$(diff <(grep -v '^@meta' "${DIR}/manifest.${host}" | LC_ALL=C sort) <(grep -v '^@meta' "${pm}" | LC_ALL=C sort) | grep '^[<>]' | awk '{print $2}' | sort -u)
        # the learned fits (oca_data/var) are refit each night on the active node and copied by the manual config
        # sync (automate/oca_config_sync.sh): a difference there is a WARN, anything else a FAIL
        # the secrets database pair differs by design: the backup nodes keep a standby database without the live
        # API keys (owner 12/06); the takeover lines below still check that it opens
        dsec=$(echo "${d}" | grep '^cfg/\.drsecrets/drtrade_secrets\.eh[dx]$')
        dfit=$(echo "${d}" | grep '^cfg/oca_data/var/')
        dhard=$(echo "${d}" | grep -v '^cfg/oca_data/var/' | grep -v '^cfg/\.drsecrets/drtrade_secrets\.eh[dx]$' | grep .)
        if [ -z "${dfit}" ] && [ -z "${dhard}" ]; then
            line PASS match "cpp/bin ($(grep -c '^bin/' "${pm}") files), oca_prod HEAD, the /etc/drcm OCA files, the crons and $(grep -c '^cfg/' "${pm}") config/secret files match ${peer_host}"
        fi
        [ -n "${dhard}" ] && line FAIL match "differs from ${peer_host} (or missing on one node): $(echo ${dhard})"
        [ -n "${dsec}" ] && line PASS match "the secrets database differs from ${peer_host}: expected, the backup nodes keep a standby copy without the live API keys"
        [ -n "${dfit}" ] && line WARN match "learned fits differ from ${peer_host} (oca_config_sync.sh sync from the active node): $(echo ${dfit})"
        both=$(comm -12 <(grep ' missing$' "${DIR}/manifest.${host}" | awk '{print $1}' | LC_ALL=C sort) <(grep ' missing$' "${pm}" | awk '{print $1}' | LC_ALL=C sort))
        [ -n "${both}" ] && line WARN match "absent on both nodes: $(echo ${both})"
    fi
else
    line WARN match "this node (${host}) is neither node of the cluster info: nothing to compare"
fi

if [ -x "${OCA_DRCM_SITE}/compare.sh" ]; then
    d=$("${OCA_DRCM_SITE}/compare.sh" 2>&1 | grep -v '^SAME')
    [ -z "${d}" ] && line PASS git "the /etc/drcm site files match claude_code_docs drtrade_drcm_site" || \
        line WARN git "the /etc/drcm site files differ from git: $(echo "${d}" | awk '{print $2}' | tr '\n' ' ')"
fi

now=$(date +%s); mine=$(( (now - NEWEST) / 60 ))
if [ "${role}" = active ]; then
    [ ${mine} -le 15 ] && line PASS data "active: the newest file is ${mine} min old (the jobs run)" || \
        line FAIL data "active: the newest file of the synced trees is ${mine} min old (the jobs do not write)"
else
    peer_newest=$(sed -n 's/^@meta .*newest=\([0-9]*\).*/\1/p' "${pm}" 2> /dev/null)
    lag=""; [ -n "${peer_newest}" ] && lag=$(( (peer_newest - NEWEST) / 60 ))
    [ -n "${lag}" ] && [ ${lag} -lt 0 ] && lag=0
    if [ ${mine} -le 20 ] && { [ -z "${lag}" ] || [ ${lag} -le 15 ]; }; then
        line PASS data "standby: synced data ${mine} min old${lag:+, ${lag} min behind ${peer_host}}"
    else
        line "$(datafail)" data "standby: synced data ${mine} min old${lag:+, ${lag} min behind ${peer_host}} (limit 15 behind, 20 old)"
    fi
    if [ "${me}" = backup ]; then
        if [ -n "$(find "${OCA_OBJREPL_HUB}" -type f -mmin -60 -print -quit 2> /dev/null)" ]; then
            line PASS data "standby: the replicated databases (${OCA_OBJREPL_HUB}) changed in the last hour"
        else
            line "$(datafail)" data "standby: nothing in ${OCA_OBJREPL_HUB} changed in the last hour (the copy hub is down or the primary's hub stopped)"
        fi
    fi
fi
newest_day=$(find "${OCA_DATA}"/db/*/export -mindepth 3 -maxdepth 3 -type f -name '[0-9][0-9].txt' 2> /dev/null | \
    sed -E 's@.*/export/([0-9]{4})/([0-9]{2})/([0-9]{2})\.txt$@\1-\2-\3@' | sort | tail -1)
yday=$(date -d yesterday +%F)
if [ -z "${newest_day}" ]; then line "$(datafail)" data "no db/*/export day files"
elif [[ ! "${newest_day}" < "${yday}" ]]; then line PASS data "newest db export day ${newest_day}"
elif [ "$(date +%H)" -lt 1 ]; then line PASS data "newest db export day ${newest_day} (yesterday's export comes at 00:15)"
else line "$(datafail)" data "newest db export day ${newest_day}, older than yesterday ${yday}"; fi

if [ "${role}" = standby ]; then
    for f in "${OCA_DRCM_ETC}/crontabs/osa_oca_failover" "${OCA_DRCM_CROND}/drtrade_fs_sync"; do
        [ -s "${f}" ] || line FAIL takeover "${f} missing"
    done
    grep -q 'osa_oca_crontab.sh' "${OCA_DRCM_ETC}/cm.cfg" 2> /dev/null || line FAIL takeover "no osaoca resource (osa_oca_crontab.sh) in ${OCA_DRCM_ETC}/cm.cfg"
    s=$("${HERE}/drsecrets.sh" status 2>&1)
    { echo "${s}" | grep -q '^database: .* present' && echo "${s}" | grep -q '^locked: *no'; } || \
        line FAIL takeover "drsecrets: $(echo "${s}" | grep -E '^(database|locked):' | tr '\n' ' ')"
    echo "${s}" | grep -q '^upload key: present' || line FAIL takeover "drsecrets: the upload key is missing"
    if [ "${me}" = backup ]; then
        crontab -l 2> /dev/null | grep -q '^[^#].*oca_repl_hub copy' || line FAIL takeover "no oca_repl_hub copy line in ${USER:-$(id -un)}'s crontab"
    fi
    printf '%s' "${OUT}" | grep -q '^FAIL  takeover' || line PASS takeover "failover crontab, drtrade_fs_sync, cm.cfg osaoca, drsecrets, upload key$( [ "${me}" = backup ] && echo ', copy hub cron')"
else
    s=$("${HERE}/oca_ha.sh" status 2>&1)
    n=$(echo "${s}" | grep -c ': running (pid'); t=$(echo "${s}" | grep -c .)
    [ "${n}" -eq "${t}" ] && [ "${t}" -gt 0 ] && line PASS active "all ${t} OCA managers run" || \
        line FAIL active "${n} of ${t} OCA managers run: $(echo "${s}" | grep -v ': running (pid' | cut -d: -f1 | tr '\n' ';')"
fi

for d in "${OCA_DRCM_VAR}" "${OCA_DRCM_LOG}"; do
    s=$(stat -c '%a %U:%G' "${d}" 2> /dev/null)
    [ "${s}" = "2775 root:drcm" ] && line PASS dirs "${d} ${s}" || line FAIL dirs "${d} is '${s:-missing}', must be 2775 root:drcm"
done

if out=$(timeout 20 "${OCA_DRCM_SERVER}" --client --command=cm_stat 2>&1) && [ -n "${out}" ]; then
    line PASS cm_stat "drcm_server cm_stat works as $(id -un)"
else
    line FAIL cm_stat "drcm_server cm_stat failed as $(id -un): $(echo "${out}" | head -1)"
fi

if [ -n "${peer}" ]; then
    if ${SSHC} "${peer}" true > /dev/null 2>&1; then
        ${SSHC} "${peer}" "ls ${OCA_DRCM_VAR}/*_failback_sync_flag" > /dev/null 2>&1; rc=$?
        # 0 = flags listed, 2 = none (ls: no match); 1 or 255 = refused (the gate) or ssh failed
        case ${rc} in 0|2) line PASS peer "ssh ${peer}: true and the flag ls work" ;;
                      *)   line FAIL peer "ssh ${peer}: the flag ls failed (rc ${rc}: refused by the gate or ssh)" ;; esac
    else
        line FAIL peer "ssh ${peer} true failed (the tunnel, the key or the gate)"
    fi
fi

[ -s "${HOME}/.msmtprc" ] && line PASS mail "~/.msmtprc present" || line FAIL mail "~/.msmtprc missing: no alert email from this node"

HEAD="${host} (${me}, ${role}$( [ "${failed_over}" = TRUE ] && echo ', failed over')) readiness: ${FAILS} FAIL, ${WARNS} WARN"
{ echo "== $(date '+%F %T %Z') ${HEAD}"; printf '%s' "${OUT}"; } | tee -a "${LOG}"
if [ ${ALERT} -eq 1 ]; then
    # each FAIL once per 6 hours: the same check and text (digits ignored) is one issue
    new=""
    while IFS= read -r l; do
        [ -n "${l}" ] || continue
        k=$(echo "${l}" | tr -d '0-9' | sha256sum | cut -c1-16)
        m="${DIR}/alerted/${k}"
        if [ ! -e "${m}" ] || [ $(( $(date +%s) - $(stat -c %Y "${m}") )) -ge 21600 ]; then new+="${l}"$'\n'; touch "${m}"; fi
    done <<< "$(printf '%s' "${OUT}" | grep '^FAIL')"
    find "${DIR}/alerted" -type f -mmin +1440 -delete 2> /dev/null
    [ -n "${new}" ] && printf '%s' "${new}" | "${HERE}/oca_alert.sh" --no-sms "OCA ${HEAD}" > /dev/null 2>&1
    [ ${REPORT} -eq 1 ] && printf '%s' "${OUT}" | "${HERE}/oca_alert.sh" --no-sms "OCA daily ${HEAD}" > /dev/null 2>&1
fi
[ ${FAILS} -gt 0 ] && exit 2
[ ${WARNS} -gt 0 ] && exit 1
exit 0
