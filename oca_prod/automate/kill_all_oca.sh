#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# kill_all_oca.sh - the master kill switch for OCA LIVE trading (Coinbase). Virtual and paper keep trading.
#
#   kill_all_oca.sh [--reason TEXT]   trip it: no new live order from this moment
#   kill_all_oca.sh --status          show it (exit 0 tripped, 1 clear)
#   kill_all_oca.sh --unkill          clear it: live trades again (by hand only, never on its own)
#
# A trip writes $OCA_DATA/trading/KILL_live, with no broker call, so it works with the network, the keys or the
# trader down. While that file exists the live and live_preview units place no new order and the live test order is
# refused (cpp/oca_trader/planner.h KillSwitch.live). An existing trip is kept as it is. The every-mode switch,
# trading/KILL (oca_trader kill / unkill), is not touched.
#
# It also turns the live switch off (trading/live_switch.json; oca_trader live-switch / halt), so nothing reaches
# Coinbase with the trade key, not even a read, until the switch is turned up again with its typed confirm. --flatten
# trips the switch only: flatten live positions with oca_trader flatten --mode live before the halt if needed.
#
# OCA_DATA (else OCA_PROD_DATA, else bash/env/set_vars.sh's default) is the production root.

set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[ -z "${OCA_DATA:-}" ] && [ -n "${OCA_PROD_DATA:-}" ] && export OCA_DATA="$OCA_PROD_DATA"
. "${HERE}/../bash/env/set_vars.sh"
TRADING="$OCA_DATA/trading"
F="$TRADING/KILL_live"

usage() { sed -n '7,11p' "$0" | sed 's/^# \{0,1\}//'; exit 2; }

action=kill reason="kill_all_oca (by hand)"
while [ $# -gt 0 ]; do
    case "$1" in
        --reason) [ $# -ge 2 ] || usage; reason="$2"; shift 2 ;;
        --flatten) echo "kill_all_oca: --flatten does not sell here (oca_trader flatten --mode live does); tripping the switch"; shift ;;
        --status) action=status; shift ;;
        --unkill) action=unkill; shift ;;
        -h|--help) usage ;;
        *) echo "kill_all_oca: unknown argument $1" >&2; usage ;;
    esac
done

if [ ! -d "$TRADING" ]; then
    echo "kill_all_oca: no trading folder at $TRADING (set OCA_DATA)" >&2
    exit 2
fi

case "$action" in
status)
    tripped=1
    if [ -e "$F" ]; then echo "TRIPPED  $F: $(cat "$F" 2>/dev/null)"; tripped=0; fi
    [ -e "$TRADING/KILL" ] && echo "also     $TRADING/KILL (every mode): $(cat "$TRADING/KILL" 2>/dev/null)" && tripped=0
    [ $tripped -eq 0 ] || echo "clear    OCA live kill switch is not tripped"
    exit $tripped
    ;;
unkill)
    if [ -e "$F" ]; then
        echo "cleared  $F (was: $(cat "$F" 2>/dev/null))"
        rm -f "$F"
    else
        echo "OCA live kill switch was not tripped"
    fi
    [ -e "$TRADING/KILL" ] && echo "note: $TRADING/KILL (every mode) is still tripped; oca_trader unkill clears it"
    exit 0
    ;;
esac

# the live switch off first (trading/live_switch.json; 12/10/2026): no live order and no live read from this moment
SW="$TRADING/live_switch.json"
printf '{"level": "off", "set_at": %s, "why": "kill_all_oca"}\n' "$(date +%s)" > "$SW.tmp.$$" && mv -f "$SW.tmp.$$" "$SW" \
    && printf '{"at": %s, "level": "off", "why": "kill_all_oca"}\n' "$(date +%s)" >> "$TRADING/live_switch.log" \
    && echo "OFF      $SW (the live switch)"
if [ -e "$F" ]; then
    echo "kept     $F (already tripped: $(cat "$F" 2>/dev/null))"
    exit 0
fi
now="$(TZ=America/New_York date +%FT%T)"
body="$(jq -cn --arg r "$reason" --arg t "$now" '{reason: $r, time: $t}')" || body="{\"reason\": \"kill_all_oca\", \"time\": \"$now\"}"
printf '%s\n' "$body" > "$F.tmp.$$" && mv -f "$F.tmp.$$" "$F"
if [ -e "$F" ]; then
    echo "TRIPPED  $F"
    echo "OCA live trading is killed: no new live order will be placed."
    exit 0
fi
echo "FAILED   $F" >&2
exit 1
