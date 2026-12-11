# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
OCA TAM: the swing trade model (buy and hold for days, weeks, possibly months).

Candidates: the 100 most traded Coinbase USD coins (no stablecoins or wrapped tokens) with at least $2M of
24h volume and 200 daily bars. Every coin is read on closed daily bars (Coinbase UTC days, closing 20:00 ET
in summer, 19:00 ET in winter).

TAM score (0-100):
  trend 30       close above the 50 and 200 day averages with the 50 above the 200 (10, or 5 above the 200
                 only), 50 day average rising (5), ADX 20+ with +DI over -DI (5), close above the 21 day EMA
                 (5), 200 day average rising (5)
  momentum 25    30 day return against BTC (10), 90 day against BTC (5), MACD over its signal (5), RSI 50-70
                 (5; 45-50 or 70-75 get 3)
  setup 25       a pullback to the 21 day EMA (up to 1 ATR above it: 15, 1-2 ATR: 8) or a breakout over the
                 prior 55 day high in the last 5 days on rising volume (15); volume trend (5); a calmer range
                 than usual, ATR under 90% of its 50 day mean (5)
  room 20        ATRs up to the 180 day high (6+ or a new high: 20, 4+: 14, 2+: 8, less: 3)

Rating: BUY (trend up, score 55+, price within 1 ATR of the 21 day EMA: buy now), PULLBACK (the same, but
stretched: the entry waits lower, at the EMA), WATCH (overheated: RSI 80+ or 3.5 ATR over the EMA, or a
score under 55), AVOID (no uptrend: close under the 50 or 200 day average, the 50 day under the 200 day (a death
cross) or the 50 day falling).

The plan (ATR = the 14 day average true range, capped so the stop is at most 35% under the entry):
  entry       half the full size, between the 21 day EMA - 0.5 ATR and the price (BUY, buy by the 3rd daily
              close) or EMA + 0.75 ATR (PULLBACK, buy by the 7th)
  average down a quarter at entry - 1.75 ATR (or the 50 day average when it is near), a quarter at
              entry - 3 ATR; only before Sell 1
  stop        1 ATR under the second add (about 4 ATR under the entry); after Sell 1 it moves to break-even
  sell points Sell 1 entry + 2 ATR (or just under the prior 55 day high) sells a third; Sell 2 entry + 4 ATR
              (or just under the 180 day high) sells half of the rest; Sell 3 entry + 7 ATR sells the rest.
              Dates come from the coin's own trend speed (21 day EMA slope in ATRs a day, 0.15-0.6)
  time stop   sell if Sell 1 has not come within twice its expected days (14-60 days)
  max hold    Sell 3's date + 30 days, at most 180 days
Sell warnings (on daily closes): close under the 50 day average or a death cross (SELL), two closes under
the 21 day EMA (TRIM; SELL after Sell 1), RSI 80+ or 4 ATR over the EMA (TRIM), a MACD cross down (WATCH;
TRIM after RSI 70+), Parabolic SAR above the price (WATCH), BTC under its 50 day (WATCH) or 200 day (TRIM)
average, no longer on Coinbase for 6 hours (SELL).
"""

from __future__ import annotations

import math
from dataclasses import dataclass

import pandas as pd

from oca_hold.data import close_time, next_close
from oca_hold.run import HoldModel, volume_pool
from oca_cip.htmlkit import esc, num, pct
from oca_cip.indicators import calculate_indicators
from oca_cip.marketdata import DataError


@dataclass
class TamSettings:
    pool: int = 100                    # the most traded coins considered
    min_quote_volume: float = 2_000_000
    history_days: int = 500
    min_bars: int = 200
    top: int = 10
    min_score: float = 55.0
    buy_days: int = 3                  # BUY: daily closes to get the entry
    pullback_days: int = 7             # PULLBACK: daily closes to get the entry
    max_hold_days: int = 180
    max_stop_pct: float = 0.35         # the stop is at most this far under the entry
    cooldown_days: int = 3
    keep_runs: int = 60


def _clamp(x, lo, hi):
    return max(lo, min(hi, x))


def _ret(close: pd.Series, days: int) -> float:
    if len(close) <= days:
        return float('nan')
    return float(close.iloc[-1] / close.iloc[-1 - days] - 1)


def indicators(daily: pd.DataFrame) -> pd.DataFrame:
    df = calculate_indicators(daily, intraday=False)
    df['EMA_21'] = df['Close'].ewm(span=21, adjust=False).mean()
    df['Dollar_Volume'] = df['Close'] * df['Volume']
    return df


class TamModel(HoldModel):
    key = 'tam'
    product = 'OCA TAM'
    product_long = 'Open Crypto Analysis Technical Analysis Model'
    title = 'Swing trades'
    noun = 'swing trades'
    card_label = 'swing'
    description = ('OCA TAM: the best 10 crypto swing trades to buy and hold for days, weeks or months, each with '
                   'an entry, average-down levels, sell points with dates and sell warnings.')
    score_help = ('TAM score 0-100: trend 30, momentum against BTC 25, setup (pullback or breakout) 25, room to '
                  'the next resistance 20.')
    watchlist_text = ('Swing trade plans (days to months) for every coin of the list: an entry with a buy-by time, '
                      'average-down levels, sell points with dates, a stop and the sell warnings.')
    plan_ratings = ('BUY', 'PULLBACK')
    weekly_stop = False
    table_columns = [('Product', 'Coin', 'ticker'), ('Score', 'Score', 'score'), ('Rating', 'Rating', 'badge'),
                     ('Price', 'Price', 'price'), ('Change_30d', '30d', 'spct'), ('RS_30', '30d vs BTC', 'spct'),
                     ('RSI_14', 'RSI', 'dec1'), ('ADX_14', 'ADX', 'dec1'), ('ATR_Pct', 'ATR / day', 'pct'),
                     ('Ext_ATR', 'ATRs over EMA 21', 'dec1'), ('Quote_Volume', '24h volume', 'big')]

    def __init__(self, settings: TamSettings | None = None):
        self.s = settings or TamSettings()
        self.history_days, self.min_bars, self.top = self.s.history_days, self.s.min_bars, self.s.top
        self.keep_runs = self.s.keep_runs

    # ------------------------------------------------------------------ market
    def context(self, data, snapshot) -> dict:
        ctx = {'fear_greed': data.fear_greed()}
        try:
            btc, price = data.daily('BTC-USD', self.history_days)
            b = indicators(btc)
            last = b.iloc[-1]
            ctx['btc'] = {'close': float(last['Close']), 'sma50': float(last['SMA_50']), 'sma200': float(last['SMA_200']),
                          'ret30': _ret(b['Close'], 30), 'ret90': _ret(b['Close'], 90), 'price': price,
                          'time': close_time(b.index[-1])}
        except DataError as error:
            ctx['btc'] = None
            ctx['btc_error'] = str(error)
        return ctx

    def universe(self, data, snapshot, ctx) -> list[tuple[str, dict]]:
        pool = volume_pool(snapshot, self.s.pool, self.s.min_quote_volume)
        return [(r['product_id'], {'Volume_Rank': r['Volume_Rank'], 'Quote_Volume': r['quote_volume_24h'],
                                   'Name': r.get('name') or ''}) for r in pool.to_dict(orient='records')]

    # ------------------------------------------------------------------ one coin
    def analyze(self, product, daily, price, snap, ctx, now) -> dict:
        df = indicators(daily)
        last, prev = df.iloc[-1], df.iloc[-2]
        close, atr = float(last['Close']), float(last['ATR_14'])
        if not atr or atr != atr:
            raise DataError("no ATR yet")
        ema21, sma50, sma200 = float(last['EMA_21']), float(last['SMA_50']), float(last['SMA_200'])
        btc = ctx.get('btc') or {}
        r30, r90 = _ret(df['Close'], 30), _ret(df['Close'], 90)
        rs30 = (1 + r30) / (1 + btc['ret30']) - 1 if btc and r30 == r30 else float('nan')
        rs90 = (1 + r90) / (1 + btc['ret90']) - 1 if btc and r90 == r90 else float('nan')
        sma50_slope = float(df['SMA_50'].iloc[-1] / df['SMA_50'].iloc[-21] - 1) if len(df) > 21 else float('nan')
        sma200_slope = float(df['SMA_200'].iloc[-1] / df['SMA_200'].iloc[-31] - 1) if len(df) > 231 else float('nan')
        ext = (close - ema21) / atr
        high55 = float(df['High'].iloc[-60:-5].max()) if len(df) > 60 else float('nan')
        high180 = float(df['High'].iloc[-181:-1].max())
        breakout = bool(high55 == high55 and (df['Close'].iloc[-5:] > high55).any())
        dv = df['Dollar_Volume']
        vol_trend = float(dv.iloc[-20:].mean() / dv.iloc[-60:].mean()) if len(df) >= 60 else float('nan')
        atr_ratio = float(atr / df['ATR_14'].iloc[-50:].mean())
        slope_atr = float((df['EMA_21'].iloc[-1] - df['EMA_21'].iloc[-11]) / 10 / atr) if len(df) > 11 else 0.0
        # A death cross (50 day under the 200 day) is a SELL warning, so it is never an uptrend to buy
        trend_up = close > sma50 and close > sma200 and sma50 > sma200 and sma50_slope > 0

        pts = {}
        pts['trend'] = ((10 if close > sma50 > sma200 else 5 if close > sma200 else 0)
                        + (5 if sma50_slope > 0 else 0)
                        + (5 if last['ADX_14'] >= 20 and last['Plus_DI'] > last['Minus_DI'] else 0)
                        + (5 if close > ema21 else 0) + (5 if sma200_slope > 0 else 0))
        rsi = float(last['RSI_14'])
        pts['momentum'] = ((10 * _clamp((rs30 + 0.05) / 0.25, 0, 1) if rs30 == rs30 else 5)
                           + (5 * _clamp((rs90 + 0.1) / 0.5, 0, 1) if rs90 == rs90 else 2.5)
                           + (5 if last['MACD'] > last['MACD_Signal'] else 0)
                           + (5 if 50 <= rsi <= 70 else 3 if 45 <= rsi < 50 or 70 < rsi <= 75 else 0))
        pullback = 15 if trend_up and -0.5 <= ext <= 1.0 else 8 if trend_up and 1.0 < ext <= 2.0 else 0
        brk = 15 if breakout and vol_trend >= 1.2 else 0
        pts['setup'] = (max(pullback, brk) + (5 if vol_trend >= 1.2 else 3 if vol_trend >= 1.0 else 0)
                        + (5 if atr_ratio <= 0.9 else 0))
        room = (high180 - close) / atr
        pts['room'] = 20 if close >= high180 or room >= 6 else 14 if room >= 4 else 8 if room >= 2 else 3
        score = round(sum(pts.values()), 1)

        hot = rsi >= 80 or ext >= 3.5
        if not trend_up:
            rating = 'AVOID'
            no_plan = ('No uptrend: ' + ', '.join(x for x, bad in (
                ('close under the 50 day average', close <= sma50), ('close under the 200 day average', close <= sma200),
                ('50 day average under the 200 day (death cross)', sma50 <= sma200),
                ('50 day average falling', not sma50_slope > 0)) if bad))
        elif hot:
            rating, no_plan = 'WATCH', f"Overheated (RSI {rsi:.0f}, {ext:.1f} ATR over the 21 day EMA): wait for a reset"
        elif score < self.s.min_score:
            rating, no_plan = 'WATCH', f"Uptrend, but the score {score:.0f} is under {self.s.min_score:.0f}"
        else:
            rating, no_plan = ('BUY' if (price - ema21) / atr <= 1.0 else 'PULLBACK'), ''

        reasons = []
        if close > sma50 > sma200:
            reasons.append('above the 50 and 200 day averages')
        if rs30 == rs30:
            reasons.append(f"30d {rs30:+.0%} vs BTC")
        if breakout:
            reasons.append('broke the 55 day high')
        if pullback == 15:
            reasons.append('pulled back to the 21 day EMA')
        if vol_trend >= 1.2:
            reasons.append(f"volume up {vol_trend - 1:.0%}")
        reasons.append(f"{room:.1f} ATR to the 180 day high" if close < high180 else 'at a 180 day high')

        macd_cross = None
        for back in range(1, 4):
            a, b = df.iloc[-back], df.iloc[-back - 1]
            if a['MACD'] < a['MACD_Signal'] and b['MACD'] >= b['MACD_Signal']:
                macd_cross = back
                break
        return {
            'Product': product, 'Name': snap.get('Name') or snap.get('name') or '', 'Score': score, 'Rating': rating,
            'No_Plan': no_plan, 'Reasons': '; '.join(reasons), 'Price': float(price), 'Close': close,
            'Change_30d': r30, 'Change_90d': r90, 'RS_30': rs30, 'RS_90': rs90, 'RSI_14': rsi,
            'ADX_14': float(last['ADX_14']), 'ATR': atr, 'ATR_Pct': atr / close, 'EMA_21': ema21, 'SMA_50': sma50,
            'SMA_200': sma200, 'Ext_ATR': ext, 'High_55': high55, 'High_180': high180, 'Breakout': breakout,
            'Volume_Trend': vol_trend, 'ATR_Ratio': atr_ratio, 'Trend_Speed': slope_atr,
            'Volume_Rank': snap.get('Volume_Rank'), 'Quote_Volume': snap.get('Quote_Volume'),
            'Trend_Points': pts['trend'], 'Momentum_Points': round(pts['momentum'], 1), 'Setup_Points': pts['setup'],
            'Room_Points': pts['room'], 'Bars': len(df), 'Data_Source': daily.attrs.get('source', ''),
            '_last': {'time': close_time(df.index[-1]), 'close': close, 'prev_close': float(prev['Close']),
                      'ema21': ema21, 'prev_ema21': float(prev['EMA_21']), 'sma50': sma50, 'sma200': sma200,
                      'rsi': rsi, 'rsi_max10': float(df['RSI_14'].iloc[-10:].max()), 'ext': ext,
                      'macd_cross': macd_cross, 'sar': int(last['SAR_Trend']), 'prev_sar': int(prev['SAR_Trend'])},
        }

    # ------------------------------------------------------------------ the plan
    def levels(self, row: dict, now) -> dict:
        s, price, atr = self.s, row['Price'], row['ATR']
        ema = row['EMA_21']
        entry = price if (price - ema) / atr <= 0.75 else ema + 0.75 * atr
        a = min(atr, s.max_stop_pct * entry / 4.0)          # the stop sits about 4 ATR under the entry
        low = max(ema - 0.5 * a, entry - 1.25 * a)
        if low >= entry:
            low = entry - 0.75 * a
        add1 = entry - 1.75 * a
        if entry - 2.5 * a <= row['SMA_50'] <= entry - 1.25 * a:
            add1 = row['SMA_50']
        add2 = min(add1 - 1.0 * a, entry - 3.0 * a)
        stop = add2 - 1.0 * a
        t1 = entry + 2 * a
        if entry + 1.5 * a <= row['High_55'] <= entry + 3 * a:
            t1 = row['High_55'] * 0.995
        t2 = entry + 4 * a
        if entry + 3.5 * a <= row['High_180'] <= entry + 6 * a:
            t2 = row['High_180'] * 0.995
        t3 = entry + 7 * a
        speed = _clamp(row.get('Trend_Speed') or 0, 0.15, 0.6)
        d1 = int(_clamp(math.ceil((t1 - entry) / a / speed), 3, 45))
        d2 = int(_clamp(math.ceil((t2 - entry) / a / speed), d1 + 2, 90))
        d3 = int(_clamp(math.ceil((t3 - entry) / a / speed), d2 + 3, 150))
        time_stop = int(_clamp(2 * d1, 14, 60))
        buy_days = s.buy_days if row['Rating'] == 'BUY' else s.pullback_days
        return {
            'entry_low': low, 'entry_high': entry, 'entry_by': next_close(now, buy_days), 'entry_weight': 0.5,
            'adds': [('Average down 1', add1, 0.25), ('Average down 2', add2, 0.25)],
            'stop': stop, 'stop_rule': 'low', 'stop_text': 'a trade at or under it sells everything',
            'targets': [('Sell 1', t1, 1 / 3, next_close(now, d1)), ('Sell 2', t2, 0.5, next_close(now, d2)),
                        ('Sell 3', t3, 1.0, next_close(now, d3))],
            'time_stop': next_close(now, time_stop),
            'time_stop_text': 'sell everything if Sell 1 has not been reached by then',
            'max_hold': next_close(now, min(d3 + 30, s.max_hold_days)),
            'breakeven_after': 1,
            'cooldown_days': s.cooldown_days,
        }

    # ------------------------------------------------------------------ sell warnings
    def warnings(self, row: dict, plan: dict | None, ctx: dict, now) -> list[dict]:
        x = row['_last']
        t, c = x['time'], x['close']
        sold_one = bool(plan and any(tg['hit'] for tg in plan['targets']))
        out = []

        def add(code, level, text):
            out.append({'code': code, 'level': level, 'text': text, 'time': t, 'price': c})

        if c < x['sma50']:
            add('below_sma50', 'SELL', f"Daily close {c:.6g} under the 50 day average {x['sma50']:.6g}: the swing "
                                       "trend is broken")
        if x['sma50'] < x['sma200']:
            add('death_cross', 'SELL', '50 day average under the 200 day average (death cross)')
        if c < x['ema21'] and x['prev_close'] < x['prev_ema21']:
            if sold_one:
                add('below_ema21', 'SELL', 'Two daily closes under the 21 day EMA after Sell 1: sell the rest')
            else:
                add('below_ema21', 'TRIM', 'Two daily closes under the 21 day EMA: momentum is fading')
        if x['rsi'] >= 80:
            add('rsi_hot', 'TRIM', f"RSI {x['rsi']:.0f}: overbought, take some profit")
        if x['ext'] >= 4:
            add('blowoff', 'TRIM', f"{x['ext']:.1f} ATR over the 21 day EMA: a blow-off move, take some profit")
        if x['macd_cross']:
            hot = x['rsi_max10'] >= 70
            add('macd_down', 'TRIM' if hot else 'WATCH',
                'MACD crossed under its signal' + (' after RSI 70+' if hot else ''))
        if x['sar'] < 0:
            add('sar_down', 'WATCH', 'Parabolic SAR is above the price')
        btc = ctx.get('btc')
        if btc and row['Product'] != 'BTC-USD':
            if btc['close'] < btc['sma200']:
                add('btc_weak', 'TRIM', 'BTC closed under its 200 day average: market risk')
            elif btc['close'] < btc['sma50']:
                add('btc_weak', 'WATCH', 'BTC closed under its 50 day average')
        return out

    # ------------------------------------------------------------------ page text
    def facts(self, row: dict) -> list[str]:
        return [f"30d {pct(row.get('Change_30d'), 1, signed=True)}",
                f"vs BTC {pct(row.get('RS_30'), 1, signed=True)}", f"RSI {num(row.get('RSI_14')) or 0:.0f}",
                f"ATR {pct(row.get('ATR_Pct'), 1)} a day",
                f"volume rank {int(row['Volume_Rank'])}" if num(row.get('Volume_Rank')) else 'watch list coin']

    def market_html(self, ctx: dict) -> str:
        parts = []
        btc = ctx.get('btc')
        if btc:
            trend = ('above its 50 and 200 day averages' if btc['close'] > btc['sma50'] and btc['close'] > btc['sma200']
                     else 'under its 200 day average' if btc['close'] < btc['sma200'] else 'under its 50 day average')
            parts.append(f'<span class="oca-session">BTC {esc(trend)}</span>')
            parts.append(f'<span class="oca-session">BTC 30d {pct(btc["ret30"], 1, signed=True)}</span>')
        fg = ctx.get('fear_greed')
        if fg:
            parts.append(f'<span class="oca-session">Fear &amp; Greed <b>{esc(fg.get("value"))}</b> '
                         f'{esc(fg.get("classification") or fg.get("label") or "")}</span>')
        return f'<div class="oca-stats">{"".join(parts)}</div>' if parts else ''

    def intro_html(self) -> str:
        return ('<p class="oca-sub">The best 10 swing trades among the 100 most traded Coinbase coins: buy and hold '
                'for days, weeks, possibly months. Each coin has a <b>plan</b> that keeps its levels and dates until it '
                'closes: buy half of the full size in the <b>entry zone</b> by the buy-by time, <b>average down</b> a '
                'quarter at each lower level (only before Sell 1), <b>sell</b> a third at Sell 1, half the rest at Sell '
                '2 and the rest at Sell 3, each with the date it is expected around, and sell everything at the '
                '<b>stop</b>, the <b>time stop</b> or a <b>SELL warning</b>. Plans are followed hour by hour, so every '
                'buy, sell and warning shows the time it happened. Daily signals use the daily close, 00:00 UTC '
                '(20:00 ET in summer, 19:00 ET in winter). The full size is what you would put into the trade in total. '
                'After Sell 1 the stop moves to break-even. Expected dates follow each coin\'s own trend speed.</p>')

    def notes_html(self) -> str:
        return (f'<p class="oca-note">{esc(self.score_help)} Rating: BUY (in an uptrend and near the 21 day EMA: '
                'buy now), PULLBACK (in an uptrend but stretched: the entry waits at the EMA), WATCH (overheated or '
                'a low score), AVOID (no uptrend). Warnings: SELL sells what is left now, TRIM takes some profit, '
                'WATCH is a heads up. After a stop or a sell signal a coin sits out for '
                f'{self.s.cooldown_days} days. Not financial advice.</p>')

