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

# ---- 12/23/2026: the live list and its changes with no restart ----
rm -f "${T}/calls"
cat > "${T}/data/etc/oca_managers.list" <<'L'
oca_trader_manager.sh --api coinbase --mode virtual
oca_hold_manager.sh --model tam
L
ok "--file names the live list once it exists" '[ "$("${T}/automate/oca_supervise.sh" --file)" = "${T}/data/etc/oca_managers.list" ]'
DRTRADE_GATE="${T}/gate_yes" "${T}/automate/oca_supervise.sh"
ok "a line taken out gets stop (core loud), the rest ensure" 'grep -qx "oca_cip_manager.sh --core loud stop" "${T}/calls" && [ "$(grep -c " ensure$" "${T}/calls")" = 2 ] && grep -q "taken out of" "${T}/data/logs/oca_supervise.log"'
rm -f "${T}/calls"
printf 'oca_trader_manager.sh   --mode virtual --api coinbase\noca_hold_manager.sh --model tam\noca_cip_manager.sh --core newcore\n' > "${T}/data/etc/oca_managers.list"
DRTRADE_GATE="${T}/gate_yes" "${T}/automate/oca_supervise.sh"
ok "a new line gets start; the same manager with its options in another order is not new" 'grep -qx "oca_cip_manager.sh --core newcore start" "${T}/calls" && ! grep -q " stop$" "${T}/calls" && [ "$(grep -c " start$" "${T}/calls")" = 1 ]'
rm -f "${T}/calls"
DRTRADE_GATE="${T}/gate_yes" "${T}/automate/oca_supervise.sh"
ok "no change: only ensures" '[ "$(grep -c " ensure$" "${T}/calls")" = 3 ] && [ "$(wc -l < "${T}/calls")" = 3 ]'
rm -f "${T}/calls"
printf '# everything commented by mistake\n' > "${T}/data/etc/oca_managers.list"
DRTRADE_GATE="${T}/gate_yes" "${T}/automate/oca_supervise.sh"
ok "a list with no manager line stops nothing" '[ ! -e "${T}/calls" ] || ! grep -q " stop$" "${T}/calls"'
printf 'oca_trader_manager.sh --api coinbase --mode virtual\noca_hold_manager.sh --model tam\noca_cip_manager.sh --core newcore\n' > "${T}/data/etc/oca_managers.list"
rm -f "${T}/calls"
DRTRADE_GATE="${T}/gate_yes" "${T}/automate/oca_supervise.sh"
ok "after an empty list the remembered lines stay (no start again)" '! grep -q " start$" "${T}/calls"'
out=$(OCA_HA_DEV_CRONTAB=/dev/null/none "${T}/automate/oca_ha.sh" status 2>&1)
ok "oca_ha follows the live list" 'printf "%s\n" "${out}" | grep -q "core newcore" && ! printf "%s\n" "${out}" | grep -q "core loud"'

# oca_core.sh on the live list, with a stand-in oca_cores (registry: public production, old dev)
mkdir -p "${T}/bash/env" "${T}/cpp/bin"
cp "${HERE}/../bash/env/"*.sh "${T}/bash/env/"
cp "${HERE}/oca_core.sh" "${T}/automate/"
cat > "${T}/cpp/bin/oca_cores" <<STUB
#!/bin/bash
case "\$1" in
  list) echo "public               production"; echo "old                  dev"; [ -e "${T}/inited" ] && echo "fresh                dev" ;;
  init) echo "init \$*" >> "${T}/calls"; touch "${T}/inited" ;;
esac
STUB
chmod +x "${T}/cpp/bin/oca_cores"
LIVE="${T}/data/etc/oca_managers.list"
cp "${LIVE}" "${T}/live_before"
o=$("${T}/automate/oca_core.sh" add fresh --hold 2>&1)
ok "oca_core add: a dry run by default (list unchanged, nothing inited)" 'cmp -s "${LIVE}" "${T}/live_before" && printf "%s" "${o}" | grep -q "DRY RUN" && ! grep -q "^init" "${T}/calls" 2>/dev/null'
rm -f "${T}/calls"
"${T}/automate/oca_core.sh" add fresh --hold --apply > /dev/null 2>&1
ok "oca_core add --apply: init + cip, trader, tam, fam lines" 'grep -q "^init init fresh" "${T}/calls" && [ "$(grep -c -- "--core fresh" "${LIVE}")" = 4 ] && grep -qx "oca_trader_manager.sh --core fresh --api coinbase --mode virtual" "${LIVE}"'
"${T}/automate/oca_core.sh" remove fresh --apply > /dev/null 2>&1
ok "oca_core remove: its lines kept as #off, none active" '[ "$(grep -c "^#off .*--core fresh" "${LIVE}")" = 4 ] && [ "$("${T}/automate/oca_supervise.sh" --list | grep -c -- "--core fresh")" = 0 ]'
rm -f "${T}/calls"
"${T}/automate/oca_core.sh" add fresh --apply > /dev/null 2>&1
ok "oca_core add brings back the lines it had (no init, no duplicates)" '[ "$("${T}/automate/oca_supervise.sh" --list | grep -c -- "--core fresh")" = 4 ] && [ ! -e "${T}/calls" ]'
ok "oca_core refuses the production core" '! "${T}/automate/oca_core.sh" remove public --apply > /dev/null 2>&1'
ok "oca_core refuses a bad name" '! "${T}/automate/oca_core.sh" add "x;rm" --apply > /dev/null 2>&1'
echo "oca_supervise tests: ${pass} passed, ${fail} failed"
[ ${fail} -eq 0 ]
