# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_common: the pieces every OCA package uses (paths, the 24/7 clock, settings, logging).

Standard library only (Python 3.9+), so the managers can import it on the system python3.
The C++ twin is oca_prod cpp/oca_common: names, settings keys and day rules are the same.

NOTICE: Any program included in this distribution is only for data analysis. It is not financial advice.
"""

__all__ = ['paths', 'clock', 'settings', 'logsetup']
