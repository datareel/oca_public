# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""The 12/23 simulator night's trader findings (oca_prod twin: trader_safety_test.cpp): btc_crash_cancel (working
buys cancelled on a fast BTC drop), news_exit (a held coin sold on a hack headline) and bars_fallback (no download
retries once the providers are down; market_follow's cache)."""

import datetime
import json
import math
import os

from oca_trader import bars_fallback
from oca_trader.settings import TradeConfigError, TradeSettings

from .pytest_compat import collect, pytest
from .test_trader import TS, Bars, Clock, env, make_trader  # noqa: F401 (the env fixture)

UTC = datetime.timezone.utc


def btc_bars(tmp_path, closes, end_et='10:20', day='2026-10-21'):
    """BTC 5 minute bars in market_follow's cache, the last one closing at end_et (EDT, UTC-4)."""
    d = tmp_path / 'var' / 'oca_market'
    f = d / 'candles' / 'FIVE_MINUTE' / day / 'BTC-USD.jsonl'
    f.parent.mkdir(parents=True, exist_ok=True)
    h, m = (int(x) for x in end_et.split(':'))
    end = datetime.datetime.fromisoformat(day).replace(hour=h + 4, minute=m, tzinfo=UTC)
    with open(f, 'w') as fh:
        for i, c in enumerate(closes):
            t = end - datetime.timedelta(minutes=5 * (len(closes) - i))
            fh.write(json.dumps({'product_id': 'BTC-USD', 'start': t.strftime('%Y-%m-%dT%H:%M:%SZ'), 'open': c,
                                 'high': c * 1.001, 'low': c * 0.999, 'close': c, 'volume': 1.0}) + '\n')
    return str(d)


def with_files(t, mdir, news=None):
    t.regime_file = os.path.join(mdir, 'regime.json')
    t.news_file = news
    return t


def test_settings_keys():
    s = TradeSettings()
    assert (s.btc_crash_cancel, s.btc_crash_pct, s.btc_crash_min, s.news_exit, s.bars_net_budget_sec) == \
        ('act', 2.0, 60, 'act', 30)


def test_settings_refuse_bad_values(tmp_path):
    for bad in ({'btc_crash_cancel': 'block'}, {'news_exit': 'yes'}, {'btc_crash_pct': 0},
                {'btc_crash_min': 5}, {'bars_net_budget_sec': -1}):
        p = tmp_path / 'ts.json'
        p.write_text(json.dumps(bad))
        with pytest.raises(TradeConfigError):
            TradeSettings.load(p)


def test_working_buys_cancelled_on_a_btc_crash(env):
    tpaths, plan, clock, bars = env
    mdir = btc_bars(tpaths.data_dir, [100.0] * 12, end_et='10:00')
    assert 'entered SOL-USD' in with_files(make_trader(env), mdir).cycle()
    assert len(make_trader(env).ledger.state().open_orders('SOL-USD', 'entry')) == 1
    # BTC 2.5% under its hour high by the 10:20 close: the buy is cancelled, nothing new is placed
    btc_bars(tpaths.data_dir, [100.0] * 8 + [99.5, 98.8, 98.0, 97.5], end_et='10:20')
    clock.set('10:25')
    t = with_files(make_trader(env), mdir)
    out = t.cycle()
    assert out.startswith('BTC -2.6% from its 60 minute high')
    assert not t.ledger.state().open_orders()
    assert [r['reason'] for r in t.ledger.records if r['event'] == 'cancel_requested'] == \
        ['BTC -2.6% from its 60 minute high: alts fall with it']


def test_btc_crash_record_keeps_the_buys_and_notes_once(env):
    tpaths, plan, clock, bars = env
    s = TS(btc_crash_cancel='record')
    mdir = btc_bars(tpaths.data_dir, [100.0] * 8 + [99.5, 98.8, 98.0, 97.5], end_et='10:00')
    clock.set('10:00')
    t = with_files(make_trader(env, s), mdir)
    assert 'entered SOL-USD' in t.cycle()
    clock.set('10:02')
    with_files(make_trader(env, s), mdir).cycle()
    t = make_trader(env, s)
    assert len([r for r in t.ledger.records if r['event'] == 'btc_crash']) == 1
    assert len(t.ledger.state().open_orders('SOL-USD', 'entry')) == 1


def test_no_crash_read_on_stale_or_short_bars(env):
    tpaths, plan, clock, bars = env
    mdir = btc_bars(tpaths.data_dir, [100.0, 90.0], end_et='10:00')            # 2 bars: no read
    assert 'entered SOL-USD' in with_files(make_trader(env), mdir).cycle()
    btc_bars(tpaths.data_dir, [100.0] * 8 + [95.0] * 4, end_et='09:30')       # newest bar closed 30 minutes ago
    at = datetime.datetime(2026, 10, 21, 14, 0, tzinfo=UTC).timestamp()       # 10:00 ET
    assert math.isnan(bars_fallback.early.btc_crash(mdir, at, 60))
    assert bars_fallback.early.btc_crash(mdir, at - 30 * 60, 60) == pytest.approx(95.0 / 100.1 - 1)
    assert math.isnan(bars_fallback.early.btc_crash('', at, 60))


def hack_news(tmp_path, product='SOL-USD', tags=('hack',), weight=3, tone='bearish'):
    p = tmp_path / 'breaking.json'
    p.write_text(json.dumps({'items': [{'id': 'n1', 'time': '2026-10-21T14:12:00Z', 'source': 'ex',
                                        'title': 'Solana bridge exploit drains $40 million in a hack', 'url': '',
                                        'tone': tone, 'weight': weight, 'tags': list(tags), 'products': [product],
                                        'market_wide': False}]}))
    return str(p)


def hold_sol(env):
    tpaths, plan, clock, bars = env
    make_trader(env).cycle()
    bars.at('10:00', 100, 100.1, 98.6, 99.8)                 # the buy at 99 fills
    clock.set('10:10')
    make_trader(env).cycle()
    assert 'SOL-USD' in make_trader(env).ledger.state().held()


def test_a_hack_headline_sells_the_held_coin(env):
    tpaths, plan, clock, bars = env
    hold_sol(env)
    news = hack_news(tpaths.data_dir)
    clock.set('10:15')
    t = with_files(make_trader(env), '', news)
    t.cycle()
    (ne,) = [r for r in t.ledger.records if r['event'] == 'news_exit']
    assert (ne['product'], ne['item'], ne['mode']) == ('SOL-USD', 'n1', 'act') and ne['result'].startswith('sold ')
    st = t.ledger.state()
    assert not st.open_orders('SOL-USD', 'exit') and st.open_orders('SOL-USD', 'flatten') or 'SOL-USD' not in st.held()
    clock.set('10:20')
    t = with_files(make_trader(env), '', news)
    t.cycle()
    assert len([r for r in t.ledger.records if r['event'] == 'news_exit']) == 1   # once


def test_news_exit_record_off_and_weaker_headlines(env):
    tpaths, plan, clock, bars = env
    hold_sol(env)
    clock.set('10:15')
    for kw in ({'tags': ('outage',)}, {'weight': 2}, {'tone': 'bullish'}, {'product': 'BTC-USD'}):
        t = with_files(make_trader(env), '', hack_news(tpaths.data_dir, **kw))
        t.cycle()
        assert not [r for r in t.ledger.records if r['event'] == 'news_exit'], kw
    news = hack_news(tpaths.data_dir)
    t = with_files(make_trader(env, TS(news_exit='off')), '', news)
    t.cycle()
    assert not [r for r in t.ledger.records if r['event'] == 'news_exit']
    for k in range(2):
        t = with_files(make_trader(env, TS(news_exit='record')), '', news)
        t.cycle()
    (ne,) = [r for r in t.ledger.records if r['event'] == 'news_exit']
    assert ne['result'] == 'recorded' and 'SOL-USD' in t.ledger.state().held()


def cache_rows(tmp_path, product, end_utc, n=6):
    f = tmp_path / 'candles' / 'FIVE_MINUTE' / end_utc.astimezone(bars_fallback.early.ET).date().isoformat() / \
        (product + '.jsonl')
    f.parent.mkdir(parents=True, exist_ok=True)
    with open(f, 'a') as fh:
        for i in range(n):
            t = end_utc - datetime.timedelta(minutes=5 * (n - i))
            fh.write(json.dumps({'product_id': product, 'start': t.strftime('%Y-%m-%dT%H:%M:%SZ'), 'open': 1.0,
                                 'high': 1.0, 'low': 1.0, 'close': 1.0 + i, 'volume': 1.0}) + '\n')


def test_bars_fallback_stops_downloading_once_the_providers_are_down(tmp_path):
    now = datetime.datetime(2026, 10, 21, 1, 30, tzinfo=UTC)            # 21:30 ET the day before
    for p in ('DOGE-USD', 'SOL-USD'):
        cache_rows(tmp_path, p, now - datetime.timedelta(minutes=5))
    calls, logs = [], []

    def down(p):
        calls.append(p)
        raise RuntimeError('every provider failed (coinbase: 503, kraken: 520)')
    cb = bars_fallback.CycleBars(down, str(tmp_path), 30, now.timestamp(), log=logs.append)
    rows = cb('DOGE-USD')
    assert [r['close'] for r in rows] == [1.0, 2.0, 3.0, 4.0, 5.0, 6.0]
    assert cb('SOL-USD') and calls == ['DOGE-USD']                     # no second download this cycle
    assert logs[0] == 'DOGE-USD: no fresh bars (every provider failed (coinbase: 503, kraken: 520)), ' \
                      'using the cache from 21:25'
    with pytest.raises(RuntimeError):
        cb('XRP-USD')                                                   # nothing cached


def test_bars_fallback_budget_and_stale_cache(tmp_path):
    now = datetime.datetime(2026, 10, 21, 14, 0, tzinfo=UTC)
    cache_rows(tmp_path, 'SOL-USD', now - datetime.timedelta(minutes=40))   # newest bar closed 40 minutes ago
    ticks = iter([0.0, 31.0, 100.0, 100.0])
    calls = []

    def slow(p):
        calls.append(p)
        return 'fresh ' + p
    cb = bars_fallback.CycleBars(slow, str(tmp_path), 30, now.timestamp(), mono=lambda: next(ticks))
    assert cb('ETH-USD') == 'fresh ETH-USD'                              # 31 s spent: the budget is gone
    with pytest.raises(RuntimeError, match='spent its 30 s'):
        cb('SOL-USD')                                                   # and the cache is stale
    assert calls == ['ETH-USD']
    assert bars_fallback.CycleBars(slow, str(tmp_path), 0, now.timestamp())('SOL-USD') == 'fresh SOL-USD'


load_tests = collect(globals())
