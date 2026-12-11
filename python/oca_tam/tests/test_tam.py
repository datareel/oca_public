# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""OCA TAM end to end on synthetic Coinbase bars: the top 10, plans followed across runs, watch lists, files."""

import json
import os
import sys

import numpy as np
import pandas as pd


from oca_tam import cli
from oca_tam.model import TamModel
from oca_hold.tests import hold_fakes as F
from oca_trader.tests.pytest_compat import collect, pytest


@pytest.fixture
def root(tmp_path):
    wl = tmp_path / 'profiles' / 'opencrypto' / 'watchlists'
    wl.mkdir(parents=True)
    (wl / 'crypto.txt').write_text('# NAME:Coins and Tokens\n# PROC:YES\nBTC\nSOL, DOGE  # comment\nNOPE\nbad!coin\n')
    (wl / 'old.txt').write_text('# PROC:NO\nETH\n')
    return tmp_path


def run(root, now=F.NOW, args=(), **kw):
    return cli.main(['--data-dir', str(root), '--log-level', 'WARNING', *args], provider=F.HoldProvider(now=now, **kw),
                    now=now)


def reports(root):
    return root / 'screeners' / 'tam' / 'reports'


def test_top_list_plans_and_files(root):
    assert run(root) == 0                                   # NEW-USD has too little history: skipped, not failed
    cand = pd.read_csv(reports(root) / 'tam_candidates.csv')
    assert 'USDC-USD' not in set(cand['Product']) and 'WBTC-USD' not in set(cand['Product'])
    rating = dict(zip(cand['Product'], cand['Rating']))
    assert rating['DOGE-USD'] == 'AVOID' and rating['PEPE-USD'] == 'WATCH'       # falling / overheated
    top = pd.read_csv(reports(root) / 'tam_top10.csv')
    assert set(top['Rating']) <= {'BUY', 'PULLBACK'} and len(top) >= 2
    for r in top.to_dict(orient='records'):              # levels in order: stop < adds < entry < sells
        assert r['Stop'] < r['Add_2'] < r['Add_1'] < r['Entry_Low'] < r['Entry_High'] < r['Sell_1'] < r['Sell_2'] \
            < r['Sell_3']
        assert r['Entry_High'] / r['Stop'] - 1 <= 0.35 / 0.65 + 1e-9
        assert pd.Timestamp(r['Sell_1_ETA']) < pd.Timestamp(r['Sell_2_ETA']) < pd.Timestamp(r['Sell_3_ETA'])
        assert pd.Timestamp(r['Sell_1_ETA']).hour in (19, 20)             # the daily close, Eastern time
    book = json.loads((reports(root) / 'tam_plans.json').read_text())
    assert set(book['active']) == set(top['Product'])
    pub = (reports(root) / 'tam_top10_public.inc.html').read_text()     # the open site's copy: OCA values only
    assert 'Every analyzed coin' in pub
    for r in top.to_dict(orient='records'):
        assert r['Product'] in pub
        for key in ('Price', 'Stop', 'Add_1', 'Add_2', 'Entry_Low', 'Entry_High', 'Sell_1', 'Sell_2', 'Sell_3'):
            v = r.get(key)
            if isinstance(v, float) and v == v:
                assert f"{v:.6g}" not in pub and f"{v:,.2f}" not in pub, key
    for text in ('<img', 'ticker.php', '>Price<', 'Market cap', 'CoinGecko', 'Fear'):
        assert text not in pub, text
    page = (reports(root) / 'tam_top10.inc.html').read_text()
    assert 'Swing trades' in page and 'Average down 1' in page and 'Sell 3' in page and 'Buy by' in page
    assert (root / 'screeners' / 'tam' / 'css' / 'oca_cip.css').exists()
    summary = json.loads((reports(root) / 'tam_summary.json').read_text())
    assert summary['top10'] == list(top['Product'])
    assert summary['active_plans'] == len(book['active']) and set(summary['warnings']) == {'SELL', 'TRIM', 'WATCH'}
    assert summary['waiting_plans'] + summary['open_positions'] <= summary['active_plans']
    assert summary['closed_plans'] == 0 and summary['closed_avg_pct'] is None
    wl = root / 'profiles' / 'opencrypto' / 'reports' / 'tam'
    html = (wl / 'crypto.inc.html').read_text()
    assert 'Coins and Tokens' in html and 'NOPE-USD' in html and 'If you hold it' in html
    assert not (wl / 'old.inc.html').exists()                              # # PROC:NO
    lists = json.loads((wl / 'watchlists.json').read_text())
    assert lists['user'] == 'opencrypto' and lists['lists'][0]['coins'] == ['BTC-USD', 'SOL-USD', 'DOGE-USD', 'NOPE-USD']
    assert (wl / 'crypto_plans.json').exists() and (wl / 'crypto.csv').exists()


def test_a_plan_is_followed_hour_by_hour_across_runs(root):
    assert run(root, args=['--no-watchlists']) == 0
    book = json.loads((reports(root) / 'tam_plans.json').read_text())
    waiting = [p for p in book['active'].values() if p['status'] == 'WAITING']
    assert waiting
    plan = waiting[0]
    product = plan['product']
    # over the next two days the coin dips into the entry zone, then runs through Sell 1
    later = F.NOW + pd.Timedelta(days=2)
    hours = int((later - F.NOW) / pd.Timedelta(hours=1))
    path = np.r_[np.linspace(plan['issued_price'], plan['entry_low'] * 1.001, 10),
                 np.linspace(plan['entry_low'] * 1.001, plan['targets'][0]['price'] * 1.01, hours - 10)]
    hourly = {product: F.hourly_path(product, F.NOW + pd.Timedelta(hours=1), path)}
    run(root, now=later, args=['--no-watchlists'], hourly=hourly)
    book = json.loads((reports(root) / 'tam_plans.json').read_text())
    p = book['active'].get(product) or next(x for x in book['closed'] if x['product'] == product)
    assert p['status'] in ('OPEN', 'SOLD', 'CLOSED'), p['status']
    assert p['entered'] and pd.Timestamp(p['entered']) > F.NOW
    assert p['targets'][0]['hit'] is not None
    assert p['current_stop'] > p['stop']                                  # break-even after Sell 1
    kinds = [e['kind'] for e in p['events']]
    assert kinds[0] == 'issued' and kinds.index('buy') < kinds.index('sell')
    assert p['issued'] == plan['issued'] and p['targets'][0]['eta'] == plan['targets'][0]['eta']   # same plan


def test_daily_bars_are_cached(root):
    run(root, args=['--no-watchlists'])
    cache = root / 'proc' / 'crypto_market_data' / 'daily' / 'SOL-USD.csv'
    assert cache.exists()
    provider = F.HoldProvider(now=F.NOW + pd.Timedelta(hours=3))
    cli.main(['--data-dir', str(root), '--log-level', 'WARNING', '--no-watchlists'], provider=provider,
             now=F.NOW + pd.Timedelta(hours=3))
    daily = [h for pid, g, h in provider.market.calls if g == 'ONE_DAY' and pid == 'SOL-USD']
    assert daily and max(daily) < 10 * 24                                  # only the last few days again


def test_usage_errors(root):
    assert run(root, args=['--top', '0']) == 64
    assert run(root, args=['bad coin!']) == 64
    assert run(root, args=['--nope']) == 64


def test_rating_and_warnings_of_a_stretched_uptrend():
    model = TamModel()
    from oca_hold.data import HoldData
    data = HoldData(F.HoldProvider(), None, F.NOW)
    ctx = model.context(data, pd.DataFrame())
    daily, price = data.daily('PEPE-USD', model.history_days)
    row = model.analyze('PEPE-USD', daily, price, {}, ctx, F.NOW)
    assert row['Rating'] == 'WATCH' and 'Overheated' in row['No_Plan']
    codes = {w['code']: w['level'] for w in model.warnings(row, None, ctx, F.NOW)}
    assert codes.get('rsi_hot') == 'TRIM' and codes.get('blowoff') == 'TRIM'


def test_a_death_cross_is_never_a_buy():
    days = pd.date_range('2025-06-01', periods=320, freq='D', tz='UTC')
    close = np.concatenate([np.linspace(300, 100, 290), np.linspace(101, 180, 30)])
    daily = pd.DataFrame({'Open': close * 0.995, 'High': close * 1.02, 'Low': close * 0.98, 'Close': close,
                          'Volume': 1e6}, index=days)
    sma50, sma200 = daily['Close'].rolling(50).mean().iloc[-1], daily['Close'].rolling(200).mean().iloc[-1]
    assert close[-1] > sma200 > sma50                       # above both averages, but in a death cross
    row = TamModel().analyze('X-USD', daily, float(close[-1]), {}, {}, F.NOW)
    assert row['Rating'] == 'AVOID' and 'death cross' in row['No_Plan']


load_tests = collect(globals())
