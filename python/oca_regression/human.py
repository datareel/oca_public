# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Human control of the CIP regression corrections (owner 11/20, "add it": OSA's regression overrides carried over), set
from the OCA models window, one file:

    $OCA_DATA/db/regression/cip/human.json
    {"apply": true,                 the trader applies the CIP corrections to its plan rows (default: not applied)
     "strength": 0.5,               0-1: every correction this fraction of its size (1 = as fitted)
     "freeze": true,                apply the frozen fit (frozen.json) instead of newer fits
     "reason": "...", "updated": "...", "by": "oca_models"}
    $OCA_DATA/db/regression/cip/frozen.json        the fit the window froze (a copy of corrections.json)

OCA applies no correction unless the owner turns it on (apply true): with no file, an unreadable one or apply false,
the trader runs on the plan as CIP wrote it. A strength only makes the corrections smaller; the fits' caps stay. The
current fit is used while it is under store.MAX_AGE_HOURS old; a frozen fit has no age limit. The trader records the
source it applied ('regression' ledger lines). oca_prod's C++ trader (cpp/oca_trader/regression_apply.h) does the same.
"""

from __future__ import annotations

import copy
import json
import logging
from dataclasses import dataclass

from . import store

log = logging.getLogger('oca_regression')


@dataclass
class Override:
    apply: bool = False
    strength: float = 1.0
    freeze: bool = False
    reason: str = ''

    def note(self) -> str:
        if not self.apply:
            return 'not applied (turned off)'
        parts = (['frozen fit'] if self.freeze else []) + (['strength %.2f' % self.strength] if self.strength < 1 else [])
        return 'human: ' + ', '.join(parts or ['on']) + (' (%s)' % self.reason if self.reason else '')


def load(model: str, data_dir=None) -> Override:
    path = store.override_file(model, 'human.json', data_dir)
    try:
        d = json.loads(path.read_text(encoding='utf-8'))
    except FileNotFoundError:
        return Override()
    except (OSError, ValueError) as error:
        log.warning("regression overrides %s unreadable (%s): corrections not applied", path, error)
        return Override()
    if not isinstance(d, dict):
        return Override()
    s = store.num(d.get('strength'))
    return Override(apply=d.get('apply') is True, strength=1.0 if s is None else store.clamp(s, 0.0, 1.0),
                    freeze=d.get('freeze') is True, reason=str(d.get('reason') or ''))


def scale(fit: dict, strength: float) -> dict:
    """The fit with every correction this fraction of its size."""
    if strength >= 1:
        return fit
    out = copy.deepcopy(fit)
    lst = out.get('list') or {}
    if store.num(lst.get('score_offset')) is not None:
        lst['score_offset'] = lst['score_offset'] * strength
    for k in ('dip_factor', 'target_factor', 'stop_factor'):
        f = store.num(lst.get(k))
        if f is not None:
            lst[k] = 1 + (f - 1) * strength
    for feat in (lst.get('features') or {}).values():
        if isinstance(feat, dict) and store.num(feat.get('points_per_sd')) is not None:
            feat['points_per_sd'] = feat['points_per_sd'] * strength
    return out


def cip_corrections(data_dir, now=None) -> tuple[dict, str]:
    """(the CIP fit to apply or {}, the source in words)."""
    o = load('cip', data_dir)
    if not o.apply:
        return {}, ''
    if o.freeze:
        doc, why = store.read_path(store.override_file('cip', 'frozen.json', data_dir), 'cip', now, float('inf'))
        if why:
            why = 'frozen fit: ' + why
    else:
        doc, why = store.read('cip', data_dir, now)
    if why:
        if ' h old ' in why:                         # one ledger line, not one an hour as the age grows
            why = 'the fit is over %.0f h old: not used' % store.MAX_AGE_HOURS
        return {}, 'none (%s); %s' % (why, o.note())
    return scale(doc, o.strength), 'CIP fit of %s (%s); %s' % (doc.get('generated'), doc.get('host'), o.note())
