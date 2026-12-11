#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
# oca_osa_news.sh: OSA's news database as OCA's first news input (12/02/2026, the owner: "need OCA and OOA to be able to
# read the OSA news database for their initial input for news"). Read only on the OSA side: it runs osa_prod's
# `automate/osa_news.sh feed` (the store's day files, no lock, nothing written there) with OCA's own cursor, and
# appends the new or changed items to OCA's data root.
#
#   automate/oca_osa_news.sh [--symbols A,B] [--hours H]     (normally through automate/oca_run.sh osa_news)
#
# Symbols: --symbols, else OCA_OSA_NEWS_SYMBOLS (etc/oca.env), else the crypto-linked US listings below (crypto
# stocks, the spot ETFs, the miners) and SPY / QQQ (the market and the macro e-mail letters).
# Writes: $OCA_DATA/var/oca_osa_news/items/YYYY-MM-DD.jsonl (the UTC day of the run; one OSA news item per line, the
# OSA store's bytes: id, symbols, time, title, summary, url, publisher(s), api(s), kind, tags, ratings ...),
# cursor.json (how far each OSA day file was read), last (Unix time of the last good run).
# OSA: OSA_REPO (default OCA_OSA_REPO from bash/env/set_vars.sh: osa_prod, the only OSA that runs) and its own data
# root (its set_vars.sh); OCA's OSA_* variables are not passed. oca_public twin of oca_prod b4daa13.
# Exit: 0 ok, 1 the OSA reader failed (nothing appended, the cursor unchanged), 64 bad arguments.
#
# NOTICE: Rules based automation from public market data. It is not financial advice.

set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "${HERE}/../bash/env/set_vars.sh" >/dev/null 2>&1
OSA_REPO=${OSA_REPO:-${OCA_OSA_REPO}}
FEED="${OSA_REPO}/automate/osa_news.sh"
OUT="${OCA_DATA}/var/oca_osa_news"
SYMS=${OCA_OSA_NEWS_SYMBOLS:-COIN,MSTR,IBIT,FBTC,GBTC,BITB,ARKB,ETHA,ETHE,FETH,BITO,MARA,RIOT,CLSK,HUT,CIFR,WULF,CORZ,BTDR,HOOD,CRCL,GLXY,BLSH,SPY,QQQ}
ARGS=()
while [ $# -gt 0 ]; do
    case "$1" in
        --symbols) SYMS=${2:?--symbols needs a list}; shift 2 ;;
        --hours) ARGS+=(--hours "${2:?--hours needs a number}"); shift 2 ;;
        *) sed -n '6,23p' "$0"; exit 64 ;;
    esac
done
[ -x "${FEED}" ] || { echo "ERROR - ${FEED} not found (OSA_REPO=${OSA_REPO})"; exit 1; }
mkdir -p "${OUT}/items"
NEXT="${OUT}/.cursor.next.$$"
TMP="${OUT}/.items.$$"
trap 'rm -f "${NEXT}" "${TMP}"' EXIT
[ -f "${OUT}/cursor.json" ] && cp -p "${OUT}/cursor.json" "${NEXT}"
if ! env -u OSA_DATA -u OSAdata -u OSA_CORE_MAIN_DATA -u OSAvar -u OSAdb OSA_REPO="${OSA_REPO}" \
        "${FEED}" feed --cursor "${NEXT}" --symbols "${SYMS}" "${ARGS[@]}" > "${TMP}"; then
    echo "ERROR - the OSA news feed failed (nothing appended)"
    exit 1
fi
N=$(wc -l < "${TMP}")
# the items first, then the cursor: a run killed in between reads the same lines again (the id says it is the same item)
[ "${N}" -gt 0 ] && cat "${TMP}" >> "${OUT}/items/$(date -u +%F).jsonl"
[ -f "${NEXT}" ] && mv -f "${NEXT}" "${OUT}/cursor.json"
date +%s > "${OUT}/last"
echo "osa news: ${N} new or changed items for ${SYMS//,/ }"
