#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# OCA desktop files (oca_public) - GNOME menu entries and task bar icons for the Python Tk OCA windows and their
# launcher (oca_prod's oca_desktop_files.sh writes the C++ windows' entries; the ids differ, so both can be installed).
#
#   oca_desktop_files.sh             dry run: print the files it would write
#   oca_desktop_files.sh --install   write them for this user
#   oca_desktop_files.sh --remove    remove them
#
# GNOME matches a Tk window to its entry by WM_CLASS (StartupWMClass): each window sets its own (oca_<x>_tk).
# This writes ~/.local/share/applications/oca_<window>_tk.desktop and oca_launcher.desktop, and the OCA coin as the
# "oca" icon (16 to 256 pixels plus a scalable SVG; the OCA site style icon, the same one oca_prod installs).
#
#   oca_cockpit_tk        Tk  every account and trader       automate/oca_cockpit_gui.sh
#   oca_trader_flow_tk    Tk  one trader's day, coin by coin automate/oca_trader_flow_gui.sh
#   oca_trades_tk         Tk  positions and results          automate/oca_trades_gui.sh
#   oca_models_tk         Tk  every model output (tabs)      automate/oca_models_gui.sh
#   oca_journal_tk        Tk  the trading journal            automate/oca_journal_gui.sh
#   oca_picks_tk          Tk  the CIP picks and their news   automate/oca_picks_gui.sh
#   oca_learn_tk          Tk  the news learning              automate/oca_learn_gui.sh
#   oca_manual_trade_tk   Tk  manual trades (virtual)        automate/oca_manual_trade_gui.sh --core dev
#   oca_settings_tk       Tk  the settings window (dev core) automate/oca_settings_gui.sh --core dev
#   oca_launcher          Tk  the OCA apps launcher          automate/oca_launcher.sh  (no category: GNOME's Other)
#
# Run again after moving the repo; the entries point at OCA_HOME (default this checkout).
#
# NOTICE: Rules based automation from public market data. It is not financial advice.

if [ -z "${OCA_HOME}" ]; then
    export OCA_HOME=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
fi

ACTION=dry_run
case "$1" in
    "") ;;
    --install) ACTION=install ;;
    --remove) ACTION=remove ;;
    -h|--help) sed -n '6,/^# NOTICE/p' "$0" | sed '$d' | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) echo "ERROR - Unknown argument $1 (use --install, --remove or no argument for a dry run)"; exit 1 ;;
esac

APPS_DIR=${XDG_DATA_HOME:-${HOME}/.local/share}/applications
ICONS_DIR=${XDG_DATA_HOME:-${HOME}/.local/share}/icons/hicolor
ICON_SRC=${OCA_HOME}/python/oca_monitor/icons
SIZES="16 24 32 48 64 128 256"
SVG_SRC=${OCA_HOME}/docs/images/oca_icon/oca-icon.svg

# id|name|comment|command|categories ("-": none, so GNOME lists it under Other; default Office;Finance;)
WINDOWS="oca_cockpit_tk|OCA Cockpit (Tk)|Every OCA account and trader in real time (oca_public)|${OCA_HOME}/automate/oca_cockpit_gui.sh
oca_trader_flow_tk|OCA Trader Flow (Tk)|One trader's day, live, one lane per coin (oca_public)|${OCA_HOME}/automate/oca_trader_flow_gui.sh
oca_trades_tk|OCA Trades (Tk)|Open positions, round trips, working orders and the P&L curve (oca_public)|${OCA_HOME}/automate/oca_trades_gui.sh
oca_models_tk|OCA Models (Tk)|Every OCA model output as tables (oca_public)|${OCA_HOME}/automate/oca_models_gui.sh
oca_journal_tk|OCA Journal (Tk)|The trader's trades, fills, lessons, refusals and loss reviews (oca_public)|${OCA_HOME}/automate/oca_journal_gui.sh
oca_picks_tk|OCA Picks (Tk)|The CIP list with each pick's plan, the trader's verdict and its headlines (oca_public)|${OCA_HOME}/automate/oca_picks_gui.sh
oca_learn_tk|OCA News Learning (Tk)|The 15% movers and whether the news saw them coming (oca_public)|${OCA_HOME}/automate/oca_learn_gui.sh
oca_manual_trade_tk|OCA Manual Trades (Tk)|Hand a buy or sell to a virtual OCA trader (oca_public)|${OCA_HOME}/automate/oca_manual_trade_gui.sh --core dev
oca_settings_tk|OCA Settings (Tk)|The dev core's trade settings, models and managers (oca_public)|${OCA_HOME}/automate/oca_settings_gui.sh --core dev
oca_launcher|OCA Apps|Pick and start the OCA Tk windows (oca_public)|${OCA_HOME}/automate/oca_launcher.sh|-"

OBSOLETE=""   # oca_settings is oca_prod's C++ entry: never remove it from here

desktop_file() {   # id name comment command categories
    cat <<EOF
[Desktop Entry]
Type=Application
Name=$2
Comment=$3
Exec=$4
Icon=oca
Terminal=false
EOF
    [ "$5" != "-" ] && echo "Categories=${5:-Office;Finance;}"
    echo "StartupWMClass=$1"
}

# Writes a file only when it is new or different, through a temp file renamed into place: GNOME Shell
# watches these folders and crashed (gnome-shell 49.4 SEGV in libgio, 2026-10-29) when every desktop
# file was truncated and rewritten at once. put SRC DEST: 0 when DEST changed, 1 when it was already so.
changed=0
put() {
    if [ -f "$2" ] && cmp -s "$1" "$2"; then return 1; fi
    mkdir -p "$(dirname "$2")"
    cp -f "$1" "$2.tmp.$$" && mv -f "$2.tmp.$$" "$2" && changed=1
}
TMP=$(mktemp) || exit 1
trap 'rm -f "${TMP}"' EXIT

if [ ! -f "${ICON_SRC}/oca_icon_64.png" ]; then
    echo "ERROR - Missing the OCA icons in ${ICON_SRC}"
    exit 1
fi

while IFS='|' read -r id name comment command categories; do
    file=${APPS_DIR}/${id}.desktop
    case ${ACTION} in
        dry_run)
            echo "Would write ${file}:"
            desktop_file "${id}" "${name}" "${comment}" "${command}" "${categories}" | sed 's/^/    /'
            ;;
        install)
            desktop_file "${id}" "${name}" "${comment}" "${command}" "${categories}" > "${TMP}"
            if put "${TMP}" "${file}"; then echo "Wrote ${file}"; else echo "Unchanged ${file}"; fi
            ;;
        remove)
            if [ -f "${file}" ]; then rm -f "${file}" && changed=1 && echo "Removed ${file}"; fi
            ;;
    esac
done <<< "${WINDOWS}"

# Entries of windows that no longer exist
for id in ${OBSOLETE}; do
    file=${APPS_DIR}/${id}.desktop
    [ -f "${file}" ] || continue
    case ${ACTION} in
        dry_run) echo "Would remove ${file} (no longer used)" ;;
        install|remove) rm -f "${file}" && changed=1 && echo "Removed ${file} (no longer used)" ;;
    esac
done

for size in ${SIZES}; do
    icon=${ICONS_DIR}/${size}x${size}/apps/oca.png
    case ${ACTION} in
        dry_run) echo "Would copy ${ICON_SRC}/oca_icon_${size}.png to ${icon}" ;;
        install) if put "${ICON_SRC}/oca_icon_${size}.png" "${icon}"; then echo "Wrote ${icon}"; else echo "Unchanged ${icon}"; fi ;;
        remove) if [ -f "${icon}" ]; then rm -f "${icon}" && changed=1 && echo "Removed ${icon}"; fi ;;
    esac
done

if [ -f "${SVG_SRC}" ]; then
    icon=${ICONS_DIR}/scalable/apps/oca.svg
    case ${ACTION} in
        dry_run) echo "Would copy ${SVG_SRC} to ${icon}" ;;
        install) if put "${SVG_SRC}" "${icon}"; then echo "Wrote ${icon}"; else echo "Unchanged ${icon}"; fi ;;
        remove) if [ -f "${icon}" ]; then rm -f "${icon}" && changed=1 && echo "Removed ${icon}"; fi ;;
    esac
fi

if [ ${ACTION} != dry_run ] && [ ${changed} = 0 ]; then
    echo "Done. Nothing changed."
elif [ ${ACTION} != dry_run ]; then
    command -v update-desktop-database > /dev/null && update-desktop-database "${APPS_DIR}" 2> /dev/null
    command -v gtk-update-icon-cache > /dev/null && gtk-update-icon-cache -q -t "${ICONS_DIR}" 2> /dev/null
    echo "Done. Open the windows again; GNOME picks up new desktop files within a few seconds."
else
    echo "Dry run: nothing written. Run with --install to write these files."
fi
exit 0
