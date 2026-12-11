#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# OCA desktop files (oca_prod) - GNOME menu entries and task bar icons for the C++ OCA windows and the prod launcher
# (osa_prod's osa_desktop_files.sh carried over).
#
#   oca_desktop_files.sh             dry run: print the files it would write
#   oca_desktop_files.sh --install   write them for this user
#   oca_desktop_files.sh --remove    remove them
#
# GNOME shows a window's icon in the task bar and the Activities overview only when a .desktop
# file matches the window: on Wayland by the application id (the program name of the C++ GUIs),
# on X11 by WM_CLASS (StartupWMClass). This writes, for the current user:
#   ~/.local/share/applications/oca_<window>.desktop     one per window below
#   ~/.local/share/icons/hicolor/<size>/apps/oca.png      the OCA site style icon, 16 to 256 pixels
#   ~/.local/share/icons/hicolor/scalable/apps/oca.svg    the same icon as SVG (docs/images/oca_icon/oca-icon.svg)
#
#   oca_cockpit           C++  every account and trader      cpp/bin/oca_cockpit
#   oca_trader_flow       C++  one trader's day, coin by coin cpp/bin/oca_trader_flow
#   oca_trades            C++  positions and results         cpp/bin/oca_trades
#   oca_models            C++  every model output (tabs)     cpp/bin/oca_models
#   oca_journal_app       C++  the trading journal           cpp/bin/oca_journal_app
#   oca_picks_app         C++  the CIP picks and their news  cpp/bin/oca_picks_app
#   oca_learn             C++  the news learning             cpp/bin/oca_learn
#   oca_manual_trade      C++  manual trades                 cpp/bin/oca_manual_trade
#   oca_settings          C++  the settings window           cpp/bin/oca_settings
#   oca_prod_launcher     C++  the OCA prod apps launcher    automate/oca_launcher.sh  (no category: GNOME's Other)
#
# The launcher's CIP, validation, regression and news tiles open oca_models on a tab, so they share its entry.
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
ICON_SRC=${OCA_HOME}/cpp/ocamon/icons
SIZES="16 24 32 48 64 128 256"
SVG_SRC=${OCA_HOME}/docs/images/oca_icon/oca-icon.svg

# id|name|comment|command|categories ("-": none, so GNOME lists it under Other; default Office;Finance;)
WINDOWS="oca_cockpit|OCA Cockpit|Every OCA account and trader in real time: P&L, positions, what each trader is doing|${OCA_HOME}/cpp/bin/oca_cockpit
oca_trader_flow|OCA Trader Flow|One trader's day, live, one lane per coin|${OCA_HOME}/cpp/bin/oca_trader_flow
oca_trades|OCA Trades|Open positions, round trips, working orders and the P&L curve|${OCA_HOME}/cpp/bin/oca_trades
oca_models|OCA Models|Every OCA model output: CIP, gainers, peak hours, market, TAM, FAM, validation, regression, news|${OCA_HOME}/cpp/bin/oca_models
oca_journal_app|OCA Journal|The trader's trades, fills, lessons, refusals and loss reviews, day by day|${OCA_HOME}/cpp/bin/oca_journal_app
oca_picks_app|OCA Picks|The CIP list with each pick's plan, the trader's verdict and its headlines|${OCA_HOME}/cpp/bin/oca_picks_app
oca_learn|OCA News Learning|The 15% movers and whether the news saw them coming|${OCA_HOME}/cpp/bin/oca_learn
oca_manual_trade|OCA Manual Trades|Hand a buy or sell to the OCA trader|${OCA_HOME}/cpp/bin/oca_manual_trade
oca_settings|OCA Settings|Every setting that can change while OCA runs|${OCA_HOME}/cpp/bin/oca_settings
oca_prod_launcher|OCA Prod Apps|Pick and start the OCA C++ windows (oca_prod)|${OCA_HOME}/automate/oca_launcher.sh|-"

OBSOLETE=""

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
