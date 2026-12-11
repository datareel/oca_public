# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
OCA FAM: the long hold model (buy and hold for months or years).

Candidates: the 100 largest coins by market cap (CoinGecko) that trade on Coinbase in USD with at least $250k
of 24h volume and a year of daily bars, no stablecoins or wrapped tokens. When CoinGecko is down, the 100 most
traded Coinbase coins are scored without the fundamentals (their points are neutral and the page says so).

FAM score (0-100):
  quality 45     market cap rank (top 10: 15, 20: 13, 50: 10, 100: 7, 200: 4), liquidity: 24h volume against
                 market cap (5%+: 8, 2%+: 6, 1%+: 4, 0.3%+: 2), supply: circulating against maximum (or total)
                 supply (90%+: 12, 75%+: 9, 50%+: 5, 30%+: 2; unknown 4), years of daily history (4+: 10, 3+: 8,
                 2+: 6, 1+: 3)
  value 25       under the all-time high (40-85%: 15, 20-40%: 10, within 20%: 5, 85-95%: 6, more: 0) and the Mayer
                 multiple, price / 200 day average (0.8 or less: 10, 1.0: 8, 1.3: 6, 1.8: 3, 2.4: 1)
  health 30      close over the 200 day average (8), the 50 week average rising (6), weekly RSI 40-65 (6; 35-75: 3),
                 a year against BTC (even or better: 6, within -20%: 3), a rising long-term trend line (4)

Rating: BUY (score 60+, Mayer 1.5 or less: accumulate now), ACCUMULATE (score 60+ but stretched: the zone waits
near the 200 day average), WATCH (score 45-60, or still in a downtrend: under a falling 50 week average),
AVOID (score under 45, or down 95%+ from its high).

The plan:
  entry        half the full size: from 10% under the price up to the price (BUY, buy by the 14th daily close),
               or 0.95-1.2x the 200 day average (ACCUMULATE, by the 60th)
  average down a quarter at 25% under the entry (or just over the 1 year low when it is 15-40% under), a quarter
               at 45% under (or just over the 2 year low when it is 35-60% under); only before Sell 1
  stop         20% under the second add, on a WEEKLY close (Sunday's daily close): the thesis is broken
  sell points  Sell 1 at 85% of the all-time high (1.5x-2.5x the entry) sells a quarter; Sell 2 at 1.3x the
               high (1.4x Sell 1 up to 5x the entry) sells a third of the rest; Sell 3 (1.5x Sell 2, at least 3x
               the entry) sells half of the rest; the last quarter rides until a sell warning or the max hold.
               Dates follow the coin's long-term trend pace (30-150% a year)
  reviews      every 90 days; max hold 4 years (about one crypto cycle)
Sell warnings: two weekly closes under the 50 week average (TRIM; SELL once Sell 1 is done), Mayer 2.4+
(TRIM) or 3+ (SELL), weekly RSI 85+ (TRIM), Fear & Greed 85+ (TRIM), a death cross in the last 10 days
(WATCH), market cap rank down 30+ places since the plan (SELL) or circulating supply up 10% (WATCH) / 25%
(TRIM) since the plan, no longer on Coinbase for 6 hours (SELL).
"""

from __future__ import annotations

import math
from dataclasses import dataclass

import numpy as np
import pandas as pd

from oca_hold.data import close_time, next_close, weekly_bars
from oca_hold.run import HoldModel, volume_pool
from oca_cip.htmlkit import big, esc, num, pct
from oca_cip.indicators import calculate_indicators
from oca_cip.marketdata import DataError


@dataclass
class FamSettings:
    pool: int = 100                      # the largest coins considered
    min_quote_volume: float = 250_000
    min_market_cap: float = 100_000_000
    history_days: int = 1500
    min_bars: int = 365
    top: int = 10
    min_score: float = 60.0
    buy_days: int = 14
    accumulate_days: int = 60
    max_hold_days: int = 1460
    review_days: int = 90
    cooldown_days: int = 14
    keep_runs: int = 60
    strict_downtrend: int = 0            # 12/08: 1 = any close under the 50 week average is a downtrend (a lagging, still
                                         # rising average let KITE, PUMP, MORPHO rate BUY on the first day of the winter)
    max_new_per_week: int = 0            # hold run.py issue: new plans in any 7 days; 0 = no limit


def _clamp(x, lo, hi):
    return max(lo, min(hi, x))


def _f(value):
    try:
        v = float(value)
    except (TypeError, ValueError):
        return float('nan')
    return v


def rsi(close: pd.Series, n: int = 14) -> pd.Series:
    delta = close.diff()
    gain = delta.clip(lower=0).ewm(alpha=1 / n, adjust=False).mean()
    loss = (-delta.clip(upper=0)).ewm(alpha=1 / n, adjust=False).mean()
    rs = gain / loss.replace(0, np.nan)
    return (100 - 100 / (1 + rs)).where(loss != 0, 100.0)


def trend_cagr(close: pd.Series, days: int = 1095) -> float:
    """The yearly growth of a straight line fitted to log prices over the last `days` days."""
    c = close.iloc[-days:]
    c = c[c > 0]
    if len(c) < 120:
        return float('nan')
    # closed-form least squares (numpy pairwise sums): the same slope as np.polyfit up to rounding, and exactly
    # reproducible in oca_prod's C++ (polyfit's SVD solve is not)
    x = np.arange(len(c), dtype=float)
    y = np.array([math.log(v) for v in c.to_numpy(float)])   # libm log: numpy's SIMD log differs in the last bit
    xc = x - x.mean()
    slope = float((xc * (y - y.mean())).sum() / (xc * xc).sum())
    return float(math.exp(slope * 365) - 1)


class FamModel(HoldModel):
    key = 'fam'
    product = 'OCA FAM'
    product_long = 'Open Crypto Analysis Fundamental Analysis Model'
    title = 'Long holds'
    noun = 'long holds'
    card_label = 'long hold'
    description = ('OCA FAM: the best 10 crypto long holds to buy and hold for months or years, each with an '
                   'accumulation zone, average-down levels, sell points with dates and sell warnings.')
    score_help = ('FAM score 0-100: quality 45 (market cap rank, liquidity, supply, history), value 25 (under the '
                  'all-time high, Mayer multiple), health 30 (200 day and 50 week averages, weekly RSI, a year vs '
                  'BTC, trend line).')
    watchlist_text = ('Long hold plans (months to years) for every coin of the list: an accumulation zone with a '
                      'buy-by time, average-down levels, sell points with dates, a weekly-close stop and the sell '
                      'warnings.')
    plan_ratings = ('BUY', 'ACCUMULATE')
    weekly_stop = True
    table_columns = [('Product', 'Coin', 'ticker'), ('Score', 'Score', 'score'), ('Rating', 'Rating', 'badge'),
                     ('Price', 'Price', 'price'), ('Rank', 'Cap rank', 'int'), ('Market_Cap', 'Market cap', 'big'),
                     ('From_ATH', 'From high', 'spct'), ('Mayer', 'Mayer', 'dec2'), ('Supply_Ratio', 'Supply out', 'pct'),
                     ('RS_1y', '1y vs BTC', 'spct'), ('Weekly_RSI', 'Weekly RSI', 'dec1'), ('Trend_CAGR', 'Trend / yr', 'spct')]

    def __init__(self, settings: FamSettings | None = None):
        self.s = settings or FamSettings()
        self.history_days, self.min_bars, self.top = self.s.history_days, self.s.min_bars, self.s.top
        self.keep_runs = self.s.keep_runs
        self.max_new_per_week = self.s.max_new_per_week

    # ------------------------------------------------------------------ market
    def context(self, data, snapshot) -> dict:
        ctx = {'fear_greed': data.fear_greed(), 'info': {}}
        try:
            info = data.coin_info(250)
            ctx['info'] = {r['symbol']: r for r in info.to_dict(orient='records')}
        except Exception as error:   # fundamentals are scored neutral without CoinGecko
            ctx['info_error'] = str(error)
        try:
            btc, _ = data.daily('BTC-USD', self.history_days)
            ctx['btc_ret1y'] = float(btc['Close'].iloc[-1] / btc['Close'].iloc[-366] - 1) if len(btc) > 366 else None
            sma200 = btc['Close'].rolling(200).mean()
            ctx['btc_mayer'] = float(btc['Close'].iloc[-1] / sma200.iloc[-1]) if len(btc) >= 200 else None
        except DataError as error:
            ctx['btc_ret1y'] = None
            ctx['btc_error'] = str(error)
        return ctx

    def universe(self, data, snapshot, ctx) -> list[tuple[str, dict]]:
        pool = volume_pool(snapshot, 1000, self.s.min_quote_volume)
        if pool.empty:
            return []
        info = ctx.get('info') or {}
        out = []
        if info:
            pool = pool.assign(cap=[_f((info.get(str(s).upper()) or {}).get('market_cap')) for s in pool['symbol']])
            pool = pool[pool['cap'] >= self.s.min_market_cap].sort_values('cap', ascending=False)
        for r in pool.head(self.s.pool).to_dict(orient='records'):
            out.append((r['product_id'], {'Name': r.get('name') or '', 'Volume_Rank': r['Volume_Rank'],
                                          'Quote_Volume': r['quote_volume_24h']}))
        return out

    # ------------------------------------------------------------------ one coin
    def analyze(self, product, daily, price, snap, ctx, now) -> dict:
        symbol = product.split('-')[0]
        info = (ctx.get('info') or {}).get(symbol) or {}
        df = calculate_indicators(daily, intraday=False)
        close = float(df['Close'].iloc[-1])
        sma200, sma50 = float(df['SMA_200'].iloc[-1]), float(df['SMA_50'].iloc[-1])
        if sma200 != sma200:
            raise DataError("no 200 day average yet")
        weekly = weekly_bars(daily)
        w_sma50 = weekly['Close'].rolling(50).mean()
        w50, w50_prev = float(w_sma50.iloc[-1]), float(w_sma50.iloc[-5]) if len(w_sma50) > 5 else float('nan')
        w_rsi = rsi(weekly['Close'])
        weekly_rsi = float(w_rsi.iloc[-1]) if len(w_rsi) > 15 else float('nan')
        n = len(df)
        low1y = float(df['Low'].iloc[-365:].min())
        low2y = float(df['Low'].iloc[-730:].min())
        ath = max(_f(info.get('ath')) if _f(info.get('ath')) == _f(info.get('ath')) else 0.0, float(df['High'].max()))
        from_ath = price / ath - 1
        mayer = price / sma200
        ret1y = float(df['Close'].iloc[-1] / df['Close'].iloc[-366] - 1) if n > 366 else float('nan')
        btc1y = ctx.get('btc_ret1y')
        rs1y = (1 + ret1y) / (1 + btc1y) - 1 if btc1y is not None and ret1y == ret1y else float('nan')
        cagr = trend_cagr(df['Close'])
        rank = _f(info.get('market_cap_rank'))
        cap = _f(info.get('market_cap'))
        vol_cap = _f(info.get('total_volume')) / cap if cap == cap and cap > 0 else float('nan')
        circ = _f(info.get('circulating_supply'))
        maxs = _f(info.get('max_supply'))
        tot = _f(info.get('total_supply'))
        denom = maxs if maxs == maxs and maxs > 0 else tot
        supply_ratio = min(1.0, circ / denom) if circ == circ and denom == denom and denom > 0 else float('nan')
        fdv = _f(info.get('fdv'))
        have_info = bool(info)

        pts = {}
        pts['rank'] = (15 if rank <= 10 else 13 if rank <= 20 else 10 if rank <= 50 else 7 if rank <= 100 else 4
                       if rank <= 200 else 0) if rank == rank else 7
        pts['liquidity'] = (8 if vol_cap >= 0.05 else 6 if vol_cap >= 0.02 else 4 if vol_cap >= 0.01 else 2
                            if vol_cap >= 0.003 else 0) if vol_cap == vol_cap else 4
        pts['supply'] = (12 if supply_ratio >= 0.9 else 9 if supply_ratio >= 0.75 else 5 if supply_ratio >= 0.5
                         else 2 if supply_ratio >= 0.3 else 0) if supply_ratio == supply_ratio else 4
        years = n / 365
        pts['history'] = 10 if years >= 4 else 8 if years >= 3 else 6 if years >= 2 else 3
        dd = -from_ath
        pts['drawdown'] = (15 if 0.4 <= dd <= 0.85 else 10 if 0.2 <= dd < 0.4 else 5 if dd < 0.2 else 6
                           if dd <= 0.95 else 0)
        pts['mayer'] = 10 if mayer <= 0.8 else 8 if mayer <= 1.0 else 6 if mayer <= 1.3 else 3 if mayer <= 1.8 \
            else 1 if mayer <= 2.4 else 0
        rising50w = w50 == w50 and w50_prev == w50_prev and w50 > w50_prev
        pts['health'] = ((8 if close > sma200 else 0) + (6 if rising50w else 0)
                         + (6 if 40 <= weekly_rsi <= 65 else 3 if 35 <= weekly_rsi <= 75 else 0)
                         + ((6 if rs1y >= 0 else 3 if rs1y >= -0.2 else 0) if rs1y == rs1y else 3)
                         + (4 if cagr == cagr and cagr > 0 else 0))
        score = round(sum(pts.values()), 1)

        downtrend = w50 == w50 and close < w50 and (bool(self.s.strict_downtrend) or not rising50w)
        if dd > 0.95:
            rating, no_plan = 'AVOID', f"Down {dd:.0%} from its high: too broken for a long hold"
        elif score < 45:
            rating, no_plan = 'AVOID', f"Score {score:.0f}: weak fundamentals, value or health"
        elif mayer >= 2.4 or weekly_rsi >= 85:
            rating, no_plan = 'WATCH', (f"Overheated (Mayer {mayer:.1f}, weekly RSI {weekly_rsi:.0f}): wait for it to "
                                        'cool off')
        elif downtrend:
            rating, no_plan = 'WATCH', ('Still in a downtrend (under a falling 50 week average): wait for a weekly '
                                        'close over it')
        elif score < self.s.min_score:
            rating, no_plan = 'WATCH', f"Score {score:.0f} is under {self.s.min_score:.0f}"
        else:
            rating, no_plan = ('BUY' if mayer <= 1.5 else 'ACCUMULATE'), ''

        reasons = []
        if rank == rank:
            reasons.append(f"market cap #{rank:.0f}")
        if supply_ratio == supply_ratio:
            reasons.append(f"{supply_ratio:.0%} of the supply out")
        reasons.append(f"{dd:.0%} under its high" if dd >= 0.05 else 'near its all-time high')
        reasons.append(f"Mayer {mayer:.2f}")
        if rs1y == rs1y:
            reasons.append(f"1y {rs1y:+.0%} vs BTC")
        if not have_info:
            reasons.append('no CoinGecko fundamentals this run (scored neutral)')

        cross = None
        s50, s200 = df['SMA_50'], df['SMA_200']
        for back in range(1, 11):
            if s50.iloc[-back] < s200.iloc[-back] and s50.iloc[-back - 1] >= s200.iloc[-back - 1]:
                cross = back
                break
        last_week = (close_time(weekly.index[-1]), float(weekly['Close'].iloc[-1])) if len(weekly) else (None, None)
        below_w50 = (len(weekly) >= 2 and w50 == w50 and weekly['Close'].iloc[-1] < w_sma50.iloc[-1]
                     and weekly['Close'].iloc[-2] < w_sma50.iloc[-2])
        return {
            'Product': product, 'Name': info.get('name') or snap.get('Name') or snap.get('name') or '',
            'Score': score, 'Rating': rating, 'No_Plan': no_plan, 'Reasons': '; '.join(reasons), 'Price': float(price),
            'Close': close, 'Rank': rank, 'Market_Cap': cap, 'FDV': fdv, 'Volume_To_Cap': vol_cap,
            'Supply_Ratio': supply_ratio, 'Circulating': circ, 'ATH': ath, 'From_ATH': from_ath, 'Mayer': mayer,
            'SMA_200': sma200, 'SMA_50': sma50, 'Week_SMA_50': w50, 'Weekly_RSI': weekly_rsi, 'Change_1y': ret1y,
            'RS_1y': rs1y, 'Trend_CAGR': cagr, 'Low_1y': low1y, 'Low_2y': low2y, 'Years': round(years, 1),
            'Fundamentals': 'CoinGecko' if have_info else 'none',
            'Quality_Points': pts['rank'] + pts['liquidity'] + pts['supply'] + pts['history'],
            'Value_Points': pts['drawdown'] + pts['mayer'], 'Health_Points': pts['health'],
            'Volume_Rank': snap.get('Volume_Rank'), 'Bars': n, 'Data_Source': daily.attrs.get('source', ''),
            '_last': {'time': close_time(df.index[-1]), 'close': close, 'mayer': close / sma200,
                      'weekly_rsi': weekly_rsi, 'cross': cross, 'week_time': last_week[0], 'week_close': last_week[1],
                      'below_w50': bool(below_w50), 'w50': w50},
        }

    # ------------------------------------------------------------------ the plan
    def levels(self, row: dict, now) -> dict:
        s, price = self.s, row['Price']
        if row['Rating'] == 'BUY':
            entry, low, days = price, price * 0.9, s.buy_days
        else:
            entry = min(price, row['SMA_200'] * 1.2)
            low, days = min(row['SMA_200'] * 0.95, entry * 0.95), s.accumulate_days
        add1 = entry * 0.75
        if entry * 0.6 <= row['Low_1y'] * 1.02 <= entry * 0.85:
            add1 = row['Low_1y'] * 1.02
        add2 = min(add1 * 0.8, entry * 0.55)
        if entry * 0.4 <= row['Low_2y'] * 1.02 <= entry * 0.65 and row['Low_2y'] * 1.02 < add1 * 0.9:
            add2 = row['Low_2y'] * 1.02
        stop = add2 * 0.8
        ath = row['ATH']
        s1 = _clamp(ath * 0.85, entry * 1.5, entry * 2.5)
        s2 = _clamp(ath * 1.3, s1 * 1.4, max(entry * 5, s1 * 1.4))
        s3 = max(s2 * 1.5, entry * 3)
        pace = _clamp(row.get('Trend_CAGR') if row.get('Trend_CAGR') == row.get('Trend_CAGR') else 0.3, 0.3, 1.5)

        def days_to(target):
            return math.log(target / entry) / math.log(1 + pace) * 365

        d1 = int(_clamp(days_to(s1), 60, 730))
        d2 = int(_clamp(days_to(s2), d1 + 60, 1095))
        d3 = int(_clamp(days_to(s3), d2 + 90, s.max_hold_days - 30))
        return {
            'entry_low': low, 'entry_high': entry, 'entry_by': next_close(now, days), 'entry_weight': 0.5,
            'adds': [('Average down 1', add1, 0.25), ('Average down 2', add2, 0.25)],
            'stop': stop, 'stop_rule': 'weekly_close',
            'stop_text': 'a weekly close (Sunday evening ET) under it sells everything: the thesis is broken',
            'targets': [('Sell 1', s1, 0.25, next_close(now, d1)), ('Sell 2', s2, 1 / 3, next_close(now, d2)),
                        ('Sell 3', s3, 0.5, next_close(now, d3))],
            'runner': ('The last quarter rides until a SELL warning (Mayer multiple 3+, weekly closes under the 50 week '
                       'average after Sell 1) or the max hold.'),
            'time_stop': None, 'max_hold': next_close(now, s.max_hold_days),
            'reviews': [next_close(now, s.review_days * i) for i in range(1, 5)],
            'breakeven_after': None, 'cooldown_days': s.cooldown_days,
            'meta': {'rank': row.get('Rank'), 'circulating': row.get('Circulating'), 'pace': pace},
        }

    # ------------------------------------------------------------------ sell warnings
    def warnings(self, row: dict, plan: dict | None, ctx: dict, now) -> list[dict]:
        x = row['_last']
        t, c = x['time'], x['close']
        sold_one = bool(plan and any(tg['hit'] for tg in plan['targets']))
        out = []

        def add(code, level, text, when=None, price=None):
            out.append({'code': code, 'level': level, 'text': text, 'time': when or t, 'price': price or c})

        if x['below_w50'] and x['week_time'] is not None:
            add('below_w50', 'SELL' if sold_one else 'TRIM',
                'Two weekly closes under the 50 week average' + (': sell the rest' if sold_one else ': the long trend '
                                                                 'is turning down'), x['week_time'], x['week_close'])
        if x['mayer'] >= 3.0:
            add('mayer', 'SELL', f"Mayer multiple {x['mayer']:.1f}: 3x the 200 day average, a cycle top zone")
        elif x['mayer'] >= 2.4:
            add('mayer', 'TRIM', f"Mayer multiple {x['mayer']:.1f}: overheated, take some profit")
        if x['weekly_rsi'] >= 85:
            add('weekly_rsi', 'TRIM', f"Weekly RSI {x['weekly_rsi']:.0f}: overbought")
        fg = ctx.get('fear_greed')
        if fg and num(fg.get('value')) is not None and num(fg.get('value')) >= 85:
            add('greed', 'TRIM', f"Fear & Greed {fg.get('value')}: extreme greed in the market", now, row['Price'])
        if x['cross']:
            add('death_cross', 'WATCH', '50 day average crossed under the 200 day average (death cross)')
        meta = (plan or {}).get('meta') or {}
        rank0, rank = num(meta.get('rank')), num(row.get('Rank'))
        if rank0 is not None and rank is not None and rank - rank0 >= 30:
            add('rank_drop', 'SELL', f"Market cap rank fell from #{rank0:.0f} to #{rank:.0f} since the plan", now,
                row['Price'])
        circ0, circ = num(meta.get('circulating')), num(row.get('Circulating'))
        if circ0 and circ and circ / circ0 - 1 >= 0.10:
            grow = circ / circ0 - 1
            add('dilution', 'TRIM' if grow >= 0.25 else 'WATCH',
                f"Circulating supply up {grow:.0%} since the plan (dilution)", now, row['Price'])
        return out

    # ------------------------------------------------------------------ page text
    def facts(self, row: dict) -> list[str]:
        rank = num(row.get('Rank'))
        return [f"cap #{rank:.0f} ({big(row.get('Market_Cap'))})" if rank else 'no CoinGecko data',
                f"{pct(-num(row.get('From_ATH')) if num(row.get('From_ATH')) is not None else None, 0)} under its high",
                f"Mayer {num(row.get('Mayer')) or 0:.2f}", f"1y vs BTC {pct(row.get('RS_1y'), 0, signed=True)}",
                f"supply out {pct(row.get('Supply_Ratio'), 0)}"]

    def market_html(self, ctx: dict) -> str:
        parts = []
        if ctx.get('btc_mayer'):
            parts.append(f'<span class="oca-session">BTC Mayer multiple <b>{ctx["btc_mayer"]:.2f}</b></span>')
        if ctx.get('btc_ret1y') is not None:
            parts.append(f'<span class="oca-session">BTC 1y {pct(ctx["btc_ret1y"], 0, signed=True)}</span>')
        fg = ctx.get('fear_greed')
        if fg:
            parts.append(f'<span class="oca-session">Fear &amp; Greed <b>{esc(fg.get("value"))}</b> '
                         f'{esc(fg.get("label") or "")}</span>')
        if ctx.get('info_error'):
            parts.append('<span class="oca-session">CoinGecko fundamentals unavailable this run: scored neutral</span>')
        return f'<div class="oca-stats">{"".join(parts)}</div>' if parts else ''

    def intro_html(self) -> str:
        return ('<p class="oca-sub">The best 10 long holds among the largest coins on Coinbase: buy and hold for months '
                'or years. Each coin has a <b>plan</b> that keeps its levels and dates until it closes: buy half of the '
                'full size in the <b>accumulation zone</b> by the buy-by time, <b>average down</b> a quarter at each '
                'lower level (only before Sell 1), <b>sell</b> a quarter at Sell 1, a third of the rest at Sell 2 and '
                'half of the rest at Sell 3, each with the date it is expected around, and let the last quarter ride '
                'until a <b>SELL warning</b>. The <b>stop</b> is a weekly close (Sunday\'s daily close, 20:00 ET in '
                'summer, 19:00 ET in winter), so a wick does not shake you out; when it closes under it, the thesis is '
                'broken. Review the coin on each review date. Plans are followed hour by hour, so every buy, sell and '
                'warning shows the time it happened. Expected dates follow each coin\'s long-term trend pace.</p>')

    def notes_html(self) -> str:
        return (f'<p class="oca-note">{esc(self.score_help)} Fundamentals come from CoinGecko. Rating: BUY (accumulate '
                'now), ACCUMULATE (a good coin, but stretched: the zone waits near the 200 day average), WATCH, '
                'AVOID. The Mayer multiple is the price over its 200 day average. Warnings: SELL sells what is left '
                f'now, TRIM takes some profit, WATCH is a heads up. After a stop or a sell signal a coin sits out for '
                f'{self.s.cooldown_days} days. Not financial advice.</p>')
