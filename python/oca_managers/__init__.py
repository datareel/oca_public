# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_managers: the OCA process managers (OSA's design, owner 11/18: "the crons only run ensure jobs"). One long-running
manager per model starts that model's runs itself on its schedule, one at a time, never overlapping, with anchors
that must start on time (the 23:55 flatten). Cron only runs `ensure` every minute (and at boot), which starts a
manager that is not running and restarts one that hung.
"""
