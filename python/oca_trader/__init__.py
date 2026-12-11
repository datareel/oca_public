# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_trader: the OCA CIP trader (a port of open_crypto's broker package, which ported the OSA SIP/Webull trader to
Coinbase). DEV (oca_public) trades the virtual broker only (virtual.py, the realistic fill model); paper and live
run in production (oca_prod). The C++ twin is oca_prod cpp/oca_trader (same settings keys and ledgers).

NOTICE: Any program included in this distribution is only for data analysis. It is not financial advice.
"""
