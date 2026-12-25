# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Rule-based headline ratings: the words a headline uses -> a tone and a weight, with the words that set it, so a
person can see why. Bearish words win a tie (a hack outweighs a partnership in the same line). Coinbase status
incidents are 'outage' items: bearish for the coins they name until resolved.
"""

from __future__ import annotations

import re

RULES = [  # (tone, weight, tag, pattern)
    ('bearish', 3, 'hack', r'\b(hack(ed|er|ers)?|exploit(ed)?|drain(ed)?|stolen|breach)\b'),
    ('bearish', 3, 'delisting', r'\b(delist(s|ed|ing)?|suspend(s|ed)? trading|halts? trading)\b'),
    ('bearish', 3, 'insolvency', r'\b(insolven\w*|bankrupt\w*|liquidat(ion|ed) of the firm|collapse[sd]?)\b'),
    ('bearish', 2, 'legal', r'\b(sec (sues|charges|lawsuit)|lawsuit|indict\w*|fraud|probe|subpoena|fine[sd])\b'),
    ('bearish', 3, 'outage', r'\b(halt(s|ed|ing)?|paus(e|es|ed|ing)|suspend(s|ed|ing)?|freez(e|es|ing)|froze|frozen) '
                             r'(all |customer |user )?(withdrawals?|deposits?)\b'),   # a solvency signal (sim 12/23)
    ('bearish', 2, 'outage', r'\b(outage|degraded|delayed (withdrawals|deposits)|down for|investigating)\b'),
    ('bearish', 2, 'selloff', r'\b(plunge[sd]?|crash(es|ed)?|tumble[sd]?|slump\w*|sell-?off|liquidations?|slide[sd]?|slid|'
                              r'drop(s|ped)?(?! (support|plans?|bids?|lawsuits?|suits?|cases?|charges|its|the))|sinks?|sank|dive[sd]?|dove)\b'),
    ('bearish', 1, 'unlock', r'\b(token unlock|unlocks?)\b'),
    ('bullish', 3, 'listing', r'\b(lists?|listed|listing|adds?) (on|to) coinbase\b|\bcoinbase (lists|adds)\b'),
    ('bullish', 3, 'etf', r'\b(etf (approv\w*|launch\w*|inflows?)|approves? .*etf)\b'),
    ('bullish', 2, 'adoption', r'\b(partnership|partners with|integrat\w*|adopt\w*|treasury (buy|purchase)\w*)\b'),
    ('bullish', 2, 'rally', r'\b(surge[sd]?|soar(s|ed)?|rall(y|ies|ied)|jump(s|ed)?|record high|all-time high)\b'),
    ('bullish', 1, 'upgrade', r'\b(upgrade|mainnet|launch(es|ed)?)\b'),
]
RESOLVED = re.compile(r':\s*(resolved|completed|postmortem)$', re.IGNORECASE)


def rate(title: str, kind: str = 'news') -> dict:
    t = title.lower()
    hits = [(tone, w, tag) for tone, w, tag, pat in RULES if re.search(pat, t)]
    if kind == 'status':
        if RESOLVED.search(title):
            return {'tone': 'neutral', 'weight': 1, 'tags': ['outage_resolved']}
        hits.append(('bearish', 2, 'outage'))
    if not hits:
        return {'tone': 'neutral', 'weight': 0, 'tags': []}
    bear = max([w for tone, w, _ in hits if tone == 'bearish'], default=0)
    bull = max([w for tone, w, _ in hits if tone == 'bullish'], default=0)
    tone = 'bearish' if bear >= bull else 'bullish'
    return {'tone': tone, 'weight': max(bear, bull), 'tags': sorted({tag for _, _, tag in hits})}
