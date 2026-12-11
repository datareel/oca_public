# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The crypto market regime, shared by every OCA model (OSA's market_regime carried over to crypto: owner 11/18, crypto
trades differently). Crypto's benchmark is BTC: its drawdown from the rolling one-year high (365 daily closes: crypto
trades every day), with what moves crypto as information:

    drawdown = 1 - BTC's last daily close / the highest daily close of the last high_days days
    bull        drawdown under correction_drawdown_pct (20: crypto's ordinary swings are about twice the stock market's)
    correction  correction_drawdown_pct to bear_drawdown_pct (20-35)
    bear        bear_drawdown_pct (35) or more; once bear, it stays bear until BTC closes over a rising SMA 200
                (the one-year high ages out in a long bear market: v2, owner 11/23)
    winter      a crypto winter (owner 11/23): BTC under a falling SMA 200 (lower than 30 days before) and either
                winter_drawdown_pct (50) or more under the cycle high (the highest close of cycle_days, 1460: one
                halving cycle) or bear for winter_bear_days (60) days in a row
    information BTC SMA 50 / 200 (golden or death cross), BTC 24 h and 7 d change, the crypto Fear & Greed index,
                BTC dominance (CoinGecko), BTC perpetual funding (Coinbase futures: crowded longs when high),
                the cycle high and drawdown, the SMA 200 30 day change, days to the next halving (next_halving)

Config ($OCA_DATA/etc/oca_regime.json; a key left out keeps its default; a bad value refuses the file):
    {"correction_drawdown_pct": 20, "bear_drawdown_pct": 35, "high_days": 365, "override": "auto"|"bull"|...,
     "cip_mode": "record", "trader_mode": "record", "winter_drawdown_pct": 50, "winter_bear_days": 60,
     "cycle_days": 1460, "next_halving": "2028-04-15"}
Output ($OCA_DATA/var/oca_market/): regime.json (state, drawdown_pct, high_close, high_date, last_close, last_date,
sma50, sma200, cross, btc_change_24h, btc_change_7d, fear_greed, fear_greed_label, btc_dominance_pct,
btc_funding_rate, since, override, computed_state, computed_at, sources) and regime_history.jsonl (one line when the
state or the day changes). Refreshed after each market_follow pass by the download repo; read-only DEV reads PROD's
file (read()). The models only record it for now ("record" modes are the hooks for later rules). Patterns, not
predictions: the regime describes where BTC is, never where it goes.
"""

from __future__ import annotations

import datetime
import json
import os
import re
import sys

from oca_common import clock, flags, paths

STATES = ('bull', 'correction', 'bear', 'winter')
OVERRIDES = ('auto',) + STATES
MODES = ('record', 'off')
DEFAULTS = {'correction_drawdown_pct': 20.0, 'bear_drawdown_pct': 35.0, 'high_days': 365, 'override': 'auto',
            'cip_mode': 'record', 'trader_mode': 'record', 'winter_drawdown_pct': 50.0, 'winter_bear_days': 60,
            'cycle_days': 1460, 'next_halving': '2028-04-15'}
SLOPE_DAYS = 30               # the SMA 200 is falling when it is under its value 30 days before
SLOW_REFRESH_SEC = 3600       # Fear & Greed and dominance: at most once an hour (carried over from the last file)


def folder(env=None, read=False):
    if read and not flags.may_download(env):
        return os.path.join(flags.main_root(env), 'var', 'oca_market')
    return os.path.join(paths.folder('var', env), 'oca_market')


def load_config(doc):
    out = dict(DEFAULTS)
    if doc is None:
        return out
    if not isinstance(doc, dict):
        raise ValueError('the regime config is not a JSON object')
    for k in ('correction_drawdown_pct', 'bear_drawdown_pct'):
        if k in doc:
            v = doc[k]
            if not isinstance(v, (int, float)) or isinstance(v, bool) or not 0 < v < 100:
                raise ValueError('%s must be a number between 0 and 100' % k)
            out[k] = float(v)
    if out['correction_drawdown_pct'] > out['bear_drawdown_pct']:
        raise ValueError('correction_drawdown_pct must not be over bear_drawdown_pct')
    if 'high_days' in doc:
        v = doc['high_days']
        if not isinstance(v, int) or isinstance(v, bool) or not 30 <= v <= 3650:
            raise ValueError('high_days must be a whole number 30-3650')
        out['high_days'] = v
    if 'winter_drawdown_pct' in doc:
        v = doc['winter_drawdown_pct']
        if not isinstance(v, (int, float)) or isinstance(v, bool) or not 0 < v < 100:
            raise ValueError('winter_drawdown_pct must be a number between 0 and 100')
        out['winter_drawdown_pct'] = float(v)
    for k, lo, hi in (('winter_bear_days', 1, 3650), ('cycle_days', 365, 3650)):
        if k in doc:
            v = doc[k]
            if not isinstance(v, int) or isinstance(v, bool) or not lo <= v <= hi:
                raise ValueError('%s must be a whole number %d-%d' % (k, lo, hi))
            out[k] = v
    if 'next_halving' in doc:
        v = doc['next_halving']
        try:
            ok = bool(re.fullmatch(r'[0-9]{4}-[0-9]{2}-[0-9]{2}', v)) and bool(datetime.date.fromisoformat(v))
        except (TypeError, ValueError):
            ok = False
        if not ok:
            raise ValueError('next_halving must be a date YYYY-MM-DD')
        out['next_halving'] = v
    if 'override' in doc:
        if doc['override'] not in OVERRIDES:
            raise ValueError('override must be one of %s' % ', '.join(OVERRIDES))
        out['override'] = doc['override']
    for k in ('cip_mode', 'trader_mode'):
        if k in doc:
            if doc[k] not in MODES:
                raise ValueError('%s must be one of %s' % (k, ', '.join(MODES)))
            out[k] = doc[k]
    return out


def read_config(env=None):
    path = os.path.join(paths.folder('etc', env), 'oca_regime.json')
    try:
        doc = json.load(open(path, encoding='utf-8'))
    except FileNotFoundError:
        return dict(DEFAULTS)
    except (OSError, ValueError):
        return dict(DEFAULTS)
    try:
        return load_config(doc)
    except ValueError:
        return dict(DEFAULTS)


def state_of(drawdown_pct, cfg):
    if drawdown_pct >= cfg['bear_drawdown_pct']:
        return 'bear'
    if drawdown_pct >= cfg['correction_drawdown_pct']:
        return 'correction'
    return 'bull'


def _sma(closes, n):
    return sum(closes[-n:]) / n if len(closes) >= n else None


def _sma200s(closes):
    """SMA 200 of each day (None before day 200), summed in order like _sma."""
    out = []
    for i in range(len(closes)):
        out.append(sum(closes[i - 199:i + 1]) / 200 if i >= 199 else None)
    return out


def compute(bars, cfg=None):
    """The regime from BTC daily bars [{'d': 'YYYY-MM-DD' (the UTC bar day), 'c': close}] (any order). `since`: the
    first day of the current computed state (each day's state from its own rolling high, the sticky bear and the
    winter test of that day)."""
    cfg = dict(DEFAULTS, **(cfg or {}))
    bars = sorted((b for b in bars if b.get('d') and isinstance(b.get('c'), (int, float)) and b['c'] > 0),
                  key=lambda b: b['d'])
    if not bars:
        raise ValueError('no bars')
    n = int(cfg['high_days'])
    cn = int(cfg['cycle_days'])
    closes = [float(b['c']) for b in bars]
    s200s = _sma200s(closes)
    states = []
    bear_run = 0
    for i in range(len(bars)):
        lo = max(0, i - n + 1)
        st = state_of((1 - closes[i] / max(closes[lo:i + 1])) * 100, cfg)
        s = s200s[i]
        prev = s200s[i - SLOPE_DAYS] if i >= SLOPE_DAYS else None
        falling = s is not None and prev is not None and s < prev
        under_falling = falling and closes[i] < s
        if st != 'bear' and states and states[-1] in ('bear', 'winter'):
            rising = s is not None and prev is not None and s > prev
            if not (rising and closes[i] > s):
                st = 'bear'                      # sticky: no way out of a bear market but over a rising SMA 200
        bear_run = bear_run + 1 if st == 'bear' else 0
        cyc = (1 - closes[i] / max(closes[max(0, i - cn + 1):i + 1])) * 100
        if under_falling and st in ('bear', 'correction') and (cyc >= cfg['winter_drawdown_pct']
                                                                or bear_run >= cfg['winter_bear_days']):
            st = 'winter'
        states.append(st)
    window = closes[-n:]
    hi = max(window)
    hi_i = len(closes) - len(window) + window.index(hi)
    dd = (1 - closes[-1] / hi) * 100
    computed = states[-1]
    since = bars[-1]['d']
    for i in range(len(states) - 1, -1, -1):
        if states[i] != computed:
            break
        since = bars[i]['d']
    s50, s200 = _sma(closes, 50), _sma(closes, 200)
    cwin = closes[-cn:]
    chi = max(cwin)
    chi_i = len(closes) - len(cwin) + cwin.index(chi)
    s_now, s_then = s200s[-1], (s200s[-1 - SLOPE_DAYS] if len(closes) > SLOPE_DAYS else None)
    last_d = datetime.date.fromisoformat(bars[-1]['d'])
    state = computed if cfg['override'] == 'auto' else cfg['override']
    return {'state': state, 'computed_state': computed, 'override': cfg['override'], 'drawdown_pct': round(dd, 4),
            'high_close': hi, 'high_date': bars[hi_i]['d'], 'last_close': closes[-1], 'last_date': bars[-1]['d'],
            'sma50': s50, 'sma200': s200,
            'cross': None if s50 is None or s200 is None else ('golden' if s50 > s200 else 'death'),
            'btc_change_24h': (closes[-1] / closes[-2] - 1) if len(closes) >= 2 else None,
            'btc_change_7d': (closes[-1] / closes[-8] - 1) if len(closes) >= 8 else None,
            'since': since, 'high_days': n,
            'thresholds': [cfg['correction_drawdown_pct'], cfg['bear_drawdown_pct']],
            'cycle_high_close': chi, 'cycle_high_date': bars[chi_i]['d'],
            'cycle_drawdown_pct': round((1 - closes[-1] / chi) * 100, 4),
            'sma200_change_30d': None if s_now is None or s_then is None else s_now / s_then - 1,
            'next_halving': cfg['next_halving'],
            'days_to_halving': (datetime.date.fromisoformat(cfg['next_halving']) - last_d).days,
            'winter_drawdown_pct': cfg['winter_drawdown_pct']}


def narrative(r):
    words = {'bull': 'a bull market', 'correction': 'a correction', 'bear': 'a bear market',
             'winter': 'a crypto winter'}
    out = 'BTC is %.1f%% under its %d day high (%s, %s): %s since %s' % (
        r['drawdown_pct'], r.get('high_days', 365), r['high_close'], r['high_date'], words[r['state']], r['since'])
    if r.get('override') not in (None, 'auto'):
        out += ' (set by hand; computed: %s)' % r['computed_state']
    extra = []
    if r.get('cycle_drawdown_pct') is not None:
        extra.append('%.1f%% under the cycle high (%s, %s)' % (r['cycle_drawdown_pct'], r['cycle_high_close'],
                                                                r['cycle_high_date']))
    if r.get('days_to_halving') is not None:
        extra.append('%d days to the halving (%s)' % (r['days_to_halving'], r['next_halving']))
    if r.get('cross'):
        extra.append('SMA 50 %s SMA 200' % ('over' if r['cross'] == 'golden' else 'under'))
    if r.get('fear_greed') is not None:
        extra.append('Fear & Greed %s (%s)' % (r['fear_greed'], r.get('fear_greed_label', '')))
    if r.get('btc_dominance_pct') is not None:
        extra.append('BTC dominance %.1f%%' % r['btc_dominance_pct'])
    if r.get('btc_funding_rate') is not None:
        extra.append('BTC perp funding %+.4f%%/h' % (100 * r['btc_funding_rate']))
    return out + ('; ' + ', '.join(extra) if extra else '') + '.'


def read(env=None):
    """The current regime (PROD's file when DEV is read only), or None."""
    path = os.path.join(folder(env, read=True), 'regime.json')
    try:
        return json.load(open(path, encoding='utf-8'))
    except (OSError, ValueError):
        return None


def refresh(market=None, env=None, now=None, slow=None):
    """Compute and write the regime. slow: a function returning {'fear_greed', 'fear_greed_label',
    'btc_dominance_pct'} (tests); by default alternative.me and CoinGecko, at most once an hour."""
    from oca_apis.providers import registry
    market = market or registry.MarketData()
    now = now or datetime.datetime.now(datetime.timezone.utc)
    cfg = read_config(env)
    start = now - datetime.timedelta(days=max(cfg['high_days'], cfg['cycle_days']) + 210)
    rows = market.candles('BTC-USD', 'ONE_DAY', start, now)
    bars = [{'d': r['start'][:10], 'c': r['close']} for r in rows]
    r = compute(bars, cfg)
    last = read(env) or {}
    fresh = last.get('slow_at') and (now.timestamp() - last['slow_at'] < SLOW_REFRESH_SEC)
    if fresh:
        sl = {k: last.get(k) for k in ('fear_greed', 'fear_greed_label', 'btc_dominance_pct')}
        r['slow_at'] = last['slow_at']
    else:
        sl = (slow or _slow)()
        r['slow_at'] = now.timestamp()
    r.update(sl)
    r['btc_funding_rate'] = None
    try:
        from oca_trader import futures as FX
        perp = FX.contract_for('BTC-USD', registry.futures_facts(), now)
        if perp and perp.get('perpetual'):
            r['btc_funding_rate'] = perp.get('funding_rate')
    except Exception:          # noqa: BLE001 - funding is information only
        pass
    r['computed_at'] = clock.stamp(now)
    r['config'] = cfg
    r['narrative'] = narrative(r)
    d = folder(env)
    os.makedirs(d, exist_ok=True)
    tmp = os.path.join(d, '.regime.json.tmp')
    with open(tmp, 'w') as f:
        json.dump(r, f, indent=1, sort_keys=True, default=str)
    os.replace(tmp, os.path.join(d, 'regime.json'))
    if not last or last.get('state') != r['state'] or last.get('last_date') != r['last_date']:
        with open(os.path.join(d, 'regime_history.jsonl'), 'a') as f:
            f.write(json.dumps({k: r.get(k) for k in ('computed_at', 'state', 'computed_state', 'drawdown_pct',
                                                       'last_date', 'last_close', 'fear_greed', 'btc_dominance_pct',
                                                       'btc_funding_rate')}, default=str) + '\n')
    return r


def _slow():
    out = {'fear_greed': None, 'fear_greed_label': '', 'btc_dominance_pct': None}
    try:
        from oca_market import sentiment
        fg = sentiment.fear_greed_rows(1)
        if fg:
            out.update(fear_greed=fg[0]['value'], fear_greed_label=fg[0]['label'])
    except Exception:          # noqa: BLE001
        pass
    try:
        from oca_apis.providers.coingecko import CoinGecko
        g = CoinGecko().get('/global') or {}
        pct = (g.get('data') or {}).get('market_cap_percentage') or {}
        if pct.get('btc') is not None:
            out['btc_dominance_pct'] = round(float(pct['btc']), 4)
    except Exception:          # noqa: BLE001
        pass
    return cmc_backup(out)


CMC = 'https://pro-api.coinmarketcap.com'


def cmc_backup(out, key=None, get=None):
    """CoinMarketCap (Basic plan, COINMARKETCAP_API_KEY) fills a missing Fear & Greed or BTC dominance (11/24; oca_prod
    oca_regime.cpp twin). The label in alternative.me's capitals (Extreme Fear)."""
    if key is None:   # the environment, else the keys store
        from oca_keys import key_source
        key = key_source.secret('COINMARKETCAP_API_KEY')[0].strip()
    if not key or (out.get('fear_greed') is not None and out.get('btc_dominance_pct') is not None):
        return out
    from oca_apis import http
    get = get or http.get_json
    h = {'X-CMC_PRO_API_KEY': key, 'Accept': 'application/json'}
    if out.get('fear_greed') is None:
        try:
            d = (get(CMC + '/v3/fear-and-greed/latest', headers=h) or {}).get('data') or {}
            if isinstance(d.get('value'), (int, float)) and not isinstance(d.get('value'), bool):
                out.update(fear_greed=int(d['value']), fear_greed_label=str(d.get('value_classification') or '').title())
        except Exception:      # noqa: BLE001
            pass
    if out.get('btc_dominance_pct') is None:
        try:
            d = (get(CMC + '/v1/global-metrics/quotes/latest', headers=h) or {}).get('data') or {}
            if isinstance(d.get('btc_dominance'), (int, float)) and not isinstance(d.get('btc_dominance'), bool):
                out['btc_dominance_pct'] = round(float(d['btc_dominance']), 4)
        except Exception:      # noqa: BLE001
            pass
    return out


def main(argv=None):
    import argparse
    p = argparse.ArgumentParser(prog='python3 -m oca_market.regime')
    p.add_argument('cmd', choices=['refresh', 'show'])
    args = p.parse_args(argv)
    if args.cmd == 'refresh':
        if not flags.may_download():
            print('skipped: %s refreshes the regime (flags/primary_download); DEV reads it' % flags.primary_download())
            return 0
        r = refresh()
    else:
        r = read()
        if r is None:
            print('no regime yet')
            return 1
    print(r['narrative'])
    return 0


if __name__ == '__main__':
    sys.exit(main())
