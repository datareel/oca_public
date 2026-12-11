# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Headline -> Coinbase coins. A coin matches by its symbol as a whole word in capitals (SOL, DOGE) or its name as a
whole word (Solana, Dogecoin). Names that are ordinary words ('Near', 'Flow', 'Gas', 'Graph' ...) and one or two
letter symbols match only as the capital symbol with a $ or in parentheses, so 'near the top' is not NEAR.
'Bitcoin' / 'BTC' and 'Ether' / 'Ethereum' / 'ETH' map to BTC-USD and ETH-USD.
"""

from __future__ import annotations

import re

COMMON_WORDS = {'near', 'flow', 'gas', 'graph', 'one', 'cash', 'band', 'mask', 'fun', 'rare', 'super', 'blur', 'core',
                'safe', 'just', 'ankr', 'ocean', 'sand', 'gala', 'ape', 'pepe', 'bonk', 'move', 'sei', 'sui', 'ondo',
                'pump', 'trump', 'hype', 'zora', 'light', 'ice', 'act', 'ai', 'arb', 'op', 'link', 'dot', 'atom',
                'ray', 'well', 'pro', 'amp', 'vvv', 'mon', 'xpl', 'zro', 'ena', 'eigen', 'aero', 'wif', 'popcat',
                'access', 'stacks', 'render', 'story', 'kite', 'wild', 'echo', 'aria', 'swell', 'spell', 'magic',
                'maple', 'harvest', 'origin', 'power', 'radiant', 'shadow', 'spark', 'storm', 'synapse', 'velo',
                'zero', 'alpha', 'degen', 'meme', 'turbo', 'moca', 'trust', 'coin', 'token', 'chain', 'protocol',
                'network', 'finance', 'dollar', 'fight', 'fed', 'gold', 'world', 'open', 'base', 'bank'}
ALIASES = {'bitcoin': 'BTC-USD', 'ether': 'ETH-USD', 'ethereum': 'ETH-USD', 'solana': 'SOL-USD', 'ripple': 'XRP-USD',
           'dogecoin': 'DOGE-USD', 'cardano': 'ADA-USD', 'avalanche': 'AVAX-USD', 'chainlink': 'LINK-USD',
           'polkadot': 'DOT-USD', 'litecoin': 'LTC-USD', 'polygon': 'POL-USD', 'tether': 'USDT-USD'}


def index(products):
    """{'symbol': {SYM: pid}, 'name': {lower name: pid}} from PRODUCT rows."""
    sym, name = {}, dict(ALIASES)
    for p in products or []:
        pid, s, n = p.get('product_id'), (p.get('symbol') or '').upper(), (p.get('name') or '').strip()
        if not pid or not s:
            continue
        sym.setdefault(s, pid)
        if n and len(n) > 3 and n.lower() not in COMMON_WORDS:
            name.setdefault(n.lower(), pid)
    return {'symbol': sym, 'name': name}


def coins(title, idx):
    """The product ids a headline names, in the order they appear (each once)."""
    found = []
    for m in re.finditer(r"\$?\(?\b[A-Za-z][A-Za-z0-9]{1,14}\b\)?", title):
        tok = m.group(0)
        word = tok.strip('$()')
        marked = tok.startswith('$') or (tok.startswith('(') and tok.endswith(')'))
        pid = None
        if word.isupper() and word in idx['symbol']:
            if len(word) > 2 and word.lower() not in COMMON_WORDS or marked:
                pid = idx['symbol'][word]
        if pid is None and word.lower() in idx['name']:
            pid = idx['name'][word.lower()]
        if pid and pid not in found:
            found.append(pid)
    for phrase, pid in idx['name'].items():   # names of two words or more ("Shiba Inu", "Internet Computer")
        if ' ' in phrase and phrase not in COMMON_WORDS and re.search(r'\b%s\b' % re.escape(phrase), title, re.IGNORECASE) and pid not in found:
            found.append(pid)
    return found
