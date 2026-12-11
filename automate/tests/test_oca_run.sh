#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# test_oca_run.sh: oca_run.sh refuses the main root, runs a job on a dev core, holds one lock per job, and the dev
# crontab file is a closed marked block whose jobs all name --core dev. Runs on a scratch OCA_DATA (run_tests.sh).
REPO=$(cd "$(dirname "$0")/../.." && pwd)
bad=0
ok() { echo "ok   $1"; }
no() { echo "FAIL $1"; bad=1; }
R=${REPO}/automate/oca_run.sh
out=$("${R}" check 2>&1); rc=$?
[ ${rc} -eq 64 ] && echo "${out}" | grep -q refusing && ok refuses_main_root || no "refuses_main_root (${rc}: ${out})"
python3 -m oca_cores.registry init dev >/dev/null || no init_dev
"${R}" --core dev check >/dev/null; rc=$?
[ ${rc} -le 2 ] && [ -f "${OCA_DATA}/cores/dev/proc/oca_process_check.json" ] && ok runs_on_dev_core || no "runs_on_dev_core (${rc})"
[ -f "${OCA_DATA}/cores/dev/proc/check.last" ] || [ ${rc} -ne 0 ] && ok stamp_rule || no stamp_rule
ls "${OCA_DATA}"/cores/dev/logs/check_*.log >/dev/null 2>&1 && ok log_written || no log_written
( exec 9>"${OCA_DATA}/cores/dev/proc/check.lock"; flock -n 9; "${R}" --core dev check >/dev/null; echo $? > "${OCA_DATA}/lockrc" )
[ "$(cat "${OCA_DATA}/lockrc")" = 3 ] && ok one_run_per_job || no "one_run_per_job ($(cat "${OCA_DATA}/lockrc"))"
"${R}" --core dev nosuchjob >/dev/null; [ $? -eq 64 ] && ok unknown_job || no unknown_job
C=${REPO}/automate/oca_public_dev.crontab
[ "$(grep -c '^# >>> OCA_PUBLIC dev crontab' "$C")" = 1 ] && [ "$(grep -c '^# <<< OCA_PUBLIC dev crontab' "$C")" = 1 ] \
    && ok crontab_markers || no crontab_markers
jobs=$(grep -E '^([0-9*]|@reboot)' "$C")
[ -n "${jobs}" ] && ! echo "${jobs}" | grep -v -- '--core dev' | grep -q . && ok crontab_dev_only || no crontab_dev_only
! grep -q 'mode paper\|mode live\|# >>> OCA crontab' <(echo "${jobs}") && ok crontab_virtual_only || no crontab_virtual_only
! echo "${jobs}" | grep -v ' ensure ' | grep -q . && ok crontab_only_ensure || no crontab_only_ensure
! grep -qE '^[A-Za-z_]+=' "$C" && ok crontab_no_variables || no crontab_no_variables
! grep -E '^([0-9*]|@reboot)' "$C" | grep -q '~' && ok crontab_no_tilde || no crontab_no_tilde
for m in cip trader news; do
    "${REPO}/automate/oca_${m}_manager.sh" status | grep -q refusing && ok "${m}_manager_refuses_main" || no "${m}_manager_refuses_main"
done
"${REPO}/automate/oca_hold_manager.sh" --core dev --model tam status | grep -q 'not running' && ok hold_status || no hold_status
out=$(OCA_DATA= OCAdata= OCA_PROD_DATA="${OCA_DATA}/no_such_root" "${R}" --core dev check 2>&1); rc=$?
[ ${rc} -eq 64 ] && echo "${out}" | grep -q 'does not exist' && [ ! -e "${OCA_DATA}/no_such_root" ] \
    && ok refuses_missing_root || no "refuses_missing_root (${rc}: ${out})"
out=$(OCA_DATA= OCAdata= OCA_PROD_DATA="${OCA_DATA}/no_such_root" "${REPO}/automate/oca_news_manager.sh" --core dev ensure 2>&1); rc=$?
[ ${rc} -eq 64 ] && [ ! -e "${OCA_DATA}/no_such_root" ] && ok ensure_refuses_missing_root || no "ensure_refuses_missing_root (${rc}: ${out})"
exit ${bad}
