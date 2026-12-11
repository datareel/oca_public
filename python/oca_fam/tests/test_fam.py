# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""OCA FAM end to end on synthetic Coinbase bars and CoinGecko fundamentals."""

import json
import os
import sys

import pandas as pd


from oca_fam import cli
from oca_fam.model import FamModel, trend_cagr
from oca_hold.tests import hold_fakes as F
from oca_trader.tests.pytest_compat import collect, pytest


def info(**over):
    rows = []
    for i, p in enumerate(F.COINS):
        sym = p.split('-')[0]
        rows.append({'symbol': sym, 'name': sym.title(), 'market_cap': 1e10 / (i + 1), 'market_cap_rank': i + 1,
                     'total_volume': 3e8 / (i + 1), 'circulating_supply': 9e8, 'total_supply': 1e9,
                     'max_supply': 1e9, 'fdv': 1.1e10 / (i + 1), 'ath': None, **over.get(sym, {})})
    return pd.DataFrame(rows)


@pytest.fixture
def root(tmp_path):
    wl = tmp_path / 'profiles' / 'opencrypto' / 'watchlists'
    wl.mkdir(parents=True)
    (wl / 'crypto.txt').write_text('# NAME:Coins and Tokens\nBTC SOL DOGE\n')
    return tmp_path


def run(root, now=F.NOW, args=(), **kw):
    return cli.main(['--data-dir', str(root), '--log-level', 'WARNING', *args], provider=F.HoldProvider(now=now, **kw),
                    now=now)


def reports(root):
    return root / 'screeners' / 'fam' / 'reports'


def test_long_hold_plans(root):
    assert run(root, info=info()) == 0                          # NEW-USD: under a year of history (skipped)
    cand = pd.read_csv(reports(root) / 'fam_candidates.csv')
    rating = dict(zip(cand['Product'], cand['Rating']))
    assert rating['DOGE-USD'] == 'AVOID'                         # down over 95% from its high
    assert rating['PEPE-USD'] == 'WATCH'                         # overheated
    assert set(cand['Fundamentals']) == {'CoinGecko'}
    top = pd.read_csv(reports(root) / 'fam_top10.csv')
    assert set(top['Rating']) <= {'BUY', 'ACCUMULATE'} and 'BTC-USD' in set(top['Product'])
    for r in top.to_dict(orient='records'):
        assert r['Stop'] < r['Add_2'] < r['Add_1'] < r['Entry_Low'] < r['Entry_High'] < r['Sell_1'] < r['Sell_2'] \
            < r['Sell_3']
        assert r['Stop_Rule'] == 'weekly_close' and pd.isna(r['Time_Stop'])
        assert (pd.Timestamp(r['Sell_1_ETA']) - pd.Timestamp(r['Issued'])).days >= 60
        assert (pd.Timestamp(r['Max_Hold']) - pd.Timestamp(r['Issued'])).days >= 1460
    pub = (reports(root) / 'fam_top10_public.inc.html').read_text()     # the open site's copy: OCA values only
    assert 'Every analyzed coin' in pub
    for r in top.to_dict(orient='records'):
        assert r['Product'] in pub
        for key in ('Price', 'Stop', 'Add_1', 'Add_2', 'Entry_Low', 'Entry_High', 'Sell_1', 'Sell_2', 'Sell_3'):
            v = r.get(key)
            if isinstance(v, float) and v == v:
                assert f"{v:.6g}" not in pub and f"{v:,.2f}" not in pub, key
    for text in ('<img', 'ticker.php', '>Price<', 'Market cap', 'CoinGecko', 'Fear'):
        assert text not in pub, text
    page = (reports(root) / 'fam_top10.inc.html').read_text()
    assert 'Long holds' in page and 'Reviews' in page and 'weekly close' in page
    assert (root / 'profiles' / 'opencrypto' / 'reports' / 'fam' / 'crypto.inc.html').exists()


def test_scored_without_coingecko(root):
    assert run(root) == 0                                        # coin_info raises: neutral fundamentals
    cand = pd.read_csv(reports(root) / 'fam_candidates.csv')
    assert set(cand['Fundamentals']) == {'none'}
    assert 'CoinGecko fundamentals unavailable' in (reports(root) / 'fam_top10.inc.html').read_text()


def test_fundamental_sell_warnings(root):
    run(root, info=info(), args=['--no-watchlists'])
    book = json.loads((reports(root) / 'fam_plans.json').read_text())
    plan = book['active']['BTC-USD']
    assert plan['meta']['rank'] == 1
    later = F.NOW + pd.Timedelta(days=3)
    run(root, now=later, info=info(BTC={'market_cap_rank': 40, 'circulating_supply': 1.2e9}), args=['--no-watchlists'])
    book = json.loads((reports(root) / 'fam_plans.json').read_text())
    closed = next(p for p in book['closed'] if p['product'] == 'BTC-USD')
    assert closed['status'] in ('SOLD', 'CANCELLED') and 'rank fell from #1 to #40' in closed['close_reason']
    assert 'BTC-USD' in book['cooldown']


def test_delisted_coin_sells(root):
    run(root, info=info(), args=['--no-watchlists'])
    book = json.loads((reports(root) / 'fam_plans.json').read_text())
    held = [p for p, x in book['active'].items() if x['status'] == 'OPEN']
    assert held
    coins = [c for c in F.COINS if c != held[0]]
    run(root, now=F.NOW + pd.Timedelta(hours=1), info=info(), coins=coins, args=['--no-watchlists'])
    book = json.loads((reports(root) / 'fam_plans.json').read_text())
    assert book['active'][held[0]]['status'] == 'OPEN'                   # one missing list never sells
    assert book['active'][held[0]]['meta']['missing_since'].startswith('2026-10-23T15:00')
    run(root, now=F.NOW + pd.Timedelta(hours=8), info=info(), coins=coins, args=['--no-watchlists'])
    book = json.loads((reports(root) / 'fam_plans.json').read_text())
    closed = next(p for p in book['closed'] if p['product'] == held[0])
    assert 'No longer trading on Coinbase' in closed['close_reason']


def test_trend_pace():
    s = pd.Series([100 * 1.5 ** (i / 365) for i in range(800)])
    assert trend_cagr(s) == pytest.approx(0.5, rel=1e-6)
    assert FamModel().plan_ratings == ('BUY', 'ACCUMULATE')


load_tests = collect(globals())
