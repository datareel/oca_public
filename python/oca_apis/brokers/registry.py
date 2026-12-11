# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The broker registry and the live gate.

API names (settings key `api`, shared with oca_prod): virtual, coinbase. Coinbase is the only real venue
(owner 11/18); Kraken and CoinGecko are data providers only.
Modes: virtual (bar simulator, no account), paper (simulated fills on the live Coinbase book), live.

THE LIVE GATE (owner 11/18: "in DEV will only use the virtual trader"): oca_public is DEV. Every trader made here
is virtual; paper and live are refused, whatever the settings, the core or the command line say. Paper and live
run only in production (oca_prod), where its own gate also refuses them for any core but the production core.
The paper / live code paths exist in oca_public only for tests against recorded data (a broker object made
with `recorded=...`, which never opens a connection).
"""

from .base import ModeRefused

API_NAMES = ('virtual', 'coinbase')
MODES = ('virtual', 'paper', 'live')
DEV_MODES = ('virtual',)
# This checkout is the development side: the gate below is fixed, not a setting
REPO_ROLE = 'dev'


def gate(mode, api='virtual', recorded=None):
    """Raise ModeRefused unless this mode may trade here. Returns the mode."""
    if mode not in MODES:
        raise ModeRefused('unknown mode %r (modes: %s)' % (mode, ', '.join(MODES)))
    if api not in API_NAMES:
        raise ModeRefused('unknown api %r (apis: %s)' % (api, ', '.join(API_NAMES)))
    if mode == 'virtual':
        return mode
    if REPO_ROLE == 'dev' and recorded is None:
        raise ModeRefused('%s mode refused: DEV (oca_public) trades virtual only; paper and live run in '
                          'production (oca_prod)' % mode)
    return mode


def make(api, mode, settings=None, recorded=None, **kw):
    """A broker for (api, mode) after the gate. The virtual broker comes in phase 4 (oca_trader)."""
    gate(mode, api, recorded)
    if api == 'coinbase':
        from .coinbase import CoinbaseBroker
        return CoinbaseBroker(mode=mode, settings=settings, recorded=recorded, **kw)
    raise ModeRefused('the virtual broker is built in phase 4 (oca_trader)')
