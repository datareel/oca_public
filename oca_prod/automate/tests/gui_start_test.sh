#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# Start test of the OCA windows in cpp/bin with no window: each one is built, the read-only windows print their
# --dump on an empty data root, and oca_launcher writes its config from the example, finds every app able to start
# and lists them by group. It never opens a window (DISPLAY is the operator's desktop on the workstation).
#   automate/tests/gui_start_test.sh
REPO=$(cd "$(dirname "$0")/../.." && pwd)
BIN=${REPO}/cpp/bin
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
fail=0
check() { if [ "$1" = 0 ]; then echo "PASS  $2"; else echo "FAIL  $2"; fail=1; fi; }

for p in oca_settings oca_cockpit oca_trader_flow oca_trades oca_models oca_manual_trade oca_launcher oca_journal_app oca_picks_app oca_learn; do
  [ -x "$BIN/$p" ]; check $? "$p is built"
done

mkdir -p "$TMP/data"
timeout 30 "$BIN/oca_cockpit" --data "$TMP/data" --dump > "$TMP/c.txt" 2>&1
grep -q "^OCA cockpit" "$TMP/c.txt"; check $? "oca_cockpit --dump on an empty data root"
timeout 30 "$BIN/oca_trader_flow" --data "$TMP/data" --dump > "$TMP/f.txt" 2>&1
grep -q "^OCA trader flow" "$TMP/f.txt"; check $? "oca_trader_flow --dump on an empty data root"
timeout 30 "$BIN/oca_trades" --data "$TMP/data" --dump > "$TMP/t.txt" 2>&1
grep -q "^OCA trades" "$TMP/t.txt"; check $? "oca_trades --dump on an empty data root"
timeout 30 "$BIN/oca_models" --data "$TMP/data" --dump > "$TMP/m.txt" 2>&1
grep -q "^== CIP day trade" "$TMP/m.txt" && grep -q "^== News" "$TMP/m.txt"; check $? "oca_models --dump: every tab on an empty data root"

for p in oca_journal_app oca_picks_app oca_learn; do
  timeout 30 "$BIN/$p" --data "$TMP/data" --dump > "$TMP/r.txt" 2>&1
  head -1 "$TMP/r.txt" | grep -q "^OCA "; check $? "$p --dump on an empty data root"
done

CFG="$TMP/launcher.cfg"
timeout 30 "$BIN/oca_launcher" --version | grep -q "version"; check $? "oca_launcher --version"
OCA_HOME=${REPO} timeout 30 "$BIN/oca_launcher" --config="$CFG" --check > "$TMP/l.txt" 2>&1
check $? "oca_launcher --check: every app of the example can start ($(tail -1 "$TMP/l.txt"))"
[ -s "$CFG" ] && grep -q '^\[OCA Cockpit\]' "$CFG"; check $? "oca_launcher wrote the config from the example"
OCA_HOME=${REPO} "$BIN/oca_launcher" --config="$CFG" --list > "$TMP/list.txt"
[ "$(grep -c $'\tMonitor\t' "$TMP/list.txt")" = 11 ] && [ "$(grep -c $'\tTrade\t' "$TMP/list.txt")" = 1 ] &&
  [ "$(grep -c $'\tSettings\t' "$TMP/list.txt")" = 1 ]
check $? "oca_launcher --list: 11 Monitor, 1 Trade, 1 Settings"

out=$(XDG_DATA_HOME="$TMP/xdg" "${REPO}/automate/oca_desktop_files.sh")
[ "$(grep -c '^Would write .*\.desktop:' <<< "$out")" = 10 ] && [ ! -e "$TMP/xdg" ]; check $? "oca_desktop_files.sh dry run: 10 entries, nothing written"
XDG_DATA_HOME="$TMP/xdg" "${REPO}/automate/oca_desktop_files.sh" --install > /dev/null
n=0; for f in "$TMP"/xdg/applications/*.desktop; do
  if command -v desktop-file-validate > /dev/null; then desktop-file-validate "$f" || n=$((n + 1)); fi
done
[ "$(ls "$TMP"/xdg/applications/*.desktop | wc -l)" = 10 ] && [ -s "$TMP/xdg/icons/hicolor/64x64/apps/oca.png" ] && [ $n = 0 ]
check $? "oca_desktop_files.sh --install into a scratch folder: 10 valid entries and the icon"

[ $fail = 0 ] && echo "ALL PASS" || echo "SOME FAILED"
exit $fail
