#!/bin/bash
# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# oca_launcher.sh - oca_prod's app launcher (cpp/bin/oca_launcher, C++; osa_prod's osa_launcher carried over): one
# window of tiles that starts every C++ OCA window (the monitor and trade windows) from a plain text config,
# ~/.config/oca/oca_prod_launcher.cfg, written from automate/oca_launcher.example.cfg on the first run (the format is
# in cpp/oca_launcher/launcher_config.h). oca_public keeps its own Python launcher for its Python Tk windows.
#
#   oca_launcher.sh [--config=FILE]          the window
#   oca_launcher.sh --list | --check         the apps and whether each can start (no display needed)
#
# NOTICE: Rules based automation from public market data. It is not financial advice.
if [ -z "${TZ}" ]; then export TZ="America/New_York"; fi
if [ -z "${OCA_HOME}" ]; then export OCA_HOME=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd); fi
source "${OCA_HOME}/bash/env/set_vars.sh" > /dev/null 2>&1
export OCA_DATA=${OCA_DATA:-${OCAdata:-${HOME}/oca_data}}
BIN=${OCA_HOME}/cpp/bin/oca_launcher
if [ ! -x "${BIN}" ]; then
    echo "ERROR - ${BIN} is not built (cpp: cmake with a static wxWidgets; see cpp/oca_launcher/README.md)" >&2
    exit 1
fi
exec "${BIN}" "$@"
