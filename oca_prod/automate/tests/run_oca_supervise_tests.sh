#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# run_oca_supervise_tests.sh - automate/oca_supervise.sh and oca_ha.sh's manager list on a scratch folder with stand-in
# manager wrappers (nothing real is started): every listed line gets `ensure` in order, comments / blanks skipped, a
# refusing node gate runs none, the off file runs none, only wrappers that print are logged, a non-wrapper line is
# skipped, --list prints the lines; oca_ha.sh status lists the cron line's CIP manager plus every list line once.
#
#   automate/tests/run_oca_supervise_tests.sh        exit 0 = all passed
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d /tmp/oca_supervise_tests_XXXXXX)
trap 'rm -rf "${T}"' EXIT
pass=0 fail=0
ok() { if eval "$2"; then echo "ok   $1"; pass=$((pass + 1)); else echo "FAIL $1"; fail=$((fail + 1)); fi; }
mkdir -p "${T}/automate" "${T}/data/logs" "${T}/data/etc"
cp "${HERE}/oca_supervise.sh" "${HERE}/oca_ha.sh" "${T}/automate/"
for w in oca_cip_manager oca_trader_manager oca_hold_manager oca_news_manager; do
    cat > "${T}/automate/${w}.sh" <<STUB
#!/bin/bash
echo "${w}.sh \$*" >> "${T}/calls"
case "\$*" in *--core\ loud*ensure) echo "started ${w}" ;; esac
case "\$*" in *status*) echo "${w} \$*: running" ;; esac
exit 0
STUB
    chmod +x "${T}/automate/${w}.sh"
done
cat > "${T}/automate/oca_managers.list" <<'L'
# comment
oca_trader_manager.sh --api coinbase --mode virtual   # trailing comment

oca_hold_manager.sh --model tam
oca_cip_manager.sh --core loud
rm -rf /
L
cp "${HERE}/oca_prod.crontab" "${T}/automate/oca_prod.crontab"
export OCA_DATA="${T}/data"
printf '#!/bin/bash\nexit 0\n' > "${T}/gate_yes"; printf '#!/bin/bash\nexit 1\n' > "${T}/gate_no"; chmod +x "${T}"/gate_*

DRTRADE_GATE="${T}/gate_yes" "${T}/automate/oca_supervise.sh"
ok "three ensures, in list order" '[ "$(cat "${T}/calls")" = "$(printf "oca_trader_manager.sh --api coinbase --mode virtual ensure\noca_hold_manager.sh --model tam ensure\noca_cip_manager.sh --core loud ensure")" ]'
ok "only the printing ensure is logged" '[ "$(grep -c ensure "${T}/data/logs/oca_supervise.log")" = 1 ] && grep -q "core loud ensure: rc 0 started oca_cip_manager" "${T}/data/logs/oca_supervise.log"'
ok "a non-wrapper line is skipped (logged)" 'grep -q "skipped (not an oca manager wrapper): rm -rf /" "${T}/data/logs/oca_supervise.log"'
ok "--list prints the 4 lines" '[ "$("${T}/automate/oca_supervise.sh" --list | wc -l)" = 4 ]'
rm -f "${T}/calls"
DRTRADE_GATE="${T}/gate_no" "${T}/automate/oca_supervise.sh"
ok "gate refuses: no ensure" '[ ! -e "${T}/calls" ]'
touch "${T}/data/etc/oca_supervise.off"
DRTRADE_GATE="${T}/gate_yes" "${T}/automate/oca_supervise.sh"
ok "off file: no ensure" '[ ! -e "${T}/calls" ]'
rm -f "${T}/data/etc/oca_supervise.off"

out=$(OCA_HA_DEV_CRONTAB=/dev/null/none "${T}/automate/oca_ha.sh" status 2>&1)
ok "oca_ha status: the cron CIP manager + 3 wrapper lines of the list" '[ "$(printf "%s\n" "${out}" | grep -c ": oca_")" = 4 ] && printf "%s\n" "${out}" | head -1 | grep -q "^oca_cip_manager.sh: "'
ok "oca_ha never runs a non-wrapper list line" '! printf "%s\n" "${out}" | grep -q "rm -rf"'
ok "the repo template keeps exactly one OCA manager ensure line (the CIP manager)" '[ "$(grep -c "^[^#].*automate/oca_[a-z_]*_manager\.sh.* ensure" "${HERE}/oca_prod.crontab")" = 1 ] && grep -q "^[^#].*automate/oca_cip_manager\.sh ensure" "${HERE}/oca_prod.crontab"'
# every active line of the repo list is supervised (19 until the gemini_ai_trader lines went #off on 12/08: count them)
ok "the repo list's active wrapper lines are all supervised" '[ "$("${HERE}/oca_supervise.sh" --list | wc -l)" = "$(grep -cE "^oca_[a-z_]+_manager\.sh" "${HERE}/oca_managers.list")" ] && [ "$("${HERE}/oca_supervise.sh" --list | wc -l)" -ge 10 ]'
echo "oca_supervise tests: ${pass} passed, ${fail} failed"
[ ${fail} -eq 0 ]
