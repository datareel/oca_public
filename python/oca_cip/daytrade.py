# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Day trade top 10: the coins most likely to run in today's trading day, each with a plan to buy low and
sell high before the daily flatten.

The trading day (crypto never closes): the US Eastern calendar day, flattened at settings.flatten_time
(23:55). A run after the flatten plans for the next day. The Coinbase trader enters only inside a
coin's peak window (see peak_hours) and trades weekends at settings.weekend_size of normal size.

Levels come from the coin's own behavior on its recent busy days (dollar volume 1.3x its 20 day average
or more, or every day when there are too few), measured from the US Eastern day's open:
  run-up = high / open - 1     how far it rose after the open
  dip    = 1 - low / open      how far it fell below the open first
and from the reference price: the latest trade.

  Start position  reference x (1 - dip 40th percentile)    the usual first dip - where you buy
  Add price       reference x (1 - dip 75th percentile)    a deeper dip to add a chunk into
  Stop / exit     reference x (1 - dip 90th percentile), at least 0.25 ATR under the add price
  Target 1..4     reference x (1 + run-up 50th / 70th / 85th / 95th percentile)
Sell a quarter at each target; after Target 2, move the stop up to your blended cost.

Entry style (as OSA SIP): Full size on a high-conviction bounce, else Scale in - never averaging down a
full position.

Day trade score (0-100), long trades only (Coinbase spot):
  expected move   25  70th percentile run-up (10% or more full)
  volume          15  relative volume (4x or more full)
  momentum        15  the 4 hour move (5% or more full); else a close near the 24 hour high
  peak hours      15  inside the coin's peak window 15, starting within 2 hours 12, within 6 hours 6
  setup           10  the CIP long setup (SAR, MACD, trend, breakout)
  liquidity       10  Coinbase spread and depth within 2% of mid (else 24 hour dollar volume)
  catalyst        10  a new Coinbase listing 10, 24 hour volume up 100% or more 6
minus collapse warnings (overbought, a pump bigger than two average days, a bearish daily trend, a wide
spread, a thin book, BTC selling off).

Not financial advice: these are rules based estimates from past behavior, not predictions.
"""

from __future__ import annotations

import datetime
import math

import numpy as np
import pandas as pd

from .signals import px, pstr

MARKET_TZ = 'America/New_York'
SELL_SHARE = '25%'
BTC = 'BTC-USD'


def _f(value):
    try:
        v = float(value)
    except (TypeError, ValueError):
        return None
    return None if math.isnan(v) or math.isinf(v) else v


def _steps(value, steps):
    if value is None:
        return 0.0
    for threshold, points in steps:
        if value >= threshold:
            return float(points)
    return 0.0


def daily_profile(daily: pd.DataFrame, lookback: int = 30) -> dict:
    """Run-up and dip percentiles from the US Eastern day's open, from complete days only."""
    d = daily[daily['Bars'] >= 20] if 'Bars' in daily else daily
    d = d.iloc[:-1] if len(d) and len(daily) and d.index[-1] == daily.index[-1] else d   # today is not done yet
    d = d.iloc[-lookback:]
    d = d[(d['Open'] > 0) & (d['High'] >= d['Low'])]
    if d.empty:
        return {}
    dollar = d['Close'] * d['Volume']
    avg20 = dollar.rolling(20, min_periods=5).mean().shift(1)
    busy = d[dollar >= 1.3 * avg20]
    sample = busy if len(busy) >= 8 else d
    runup = (sample['High'] / sample['Open'] - 1).clip(lower=0)
    dip = (1 - sample['Low'] / sample['Open']).clip(lower=0)
    out = {f'Runup_P{p}': float(runup.quantile(p / 100)) for p in (50, 70, 85, 95)}
    out.update({f'Dip_P{p}': float(dip.quantile(p / 100)) for p in (40, 75, 90)})
    out.update({'Profile_Days': int(len(sample)), 'Profile_Busy_Days': bool(len(busy) >= 8)})
    return out


# The trading day in blocks that cover all 24 hours (US Eastern, hourly bar boundaries), named for the
# session that drives each: every pick gets its own entry and exit levels for every block
BLOCKS = [('Asia', 0, 4), ('Europe', 4, 9), ('US', 9, 16), ('US evening', 16, 20), ('Asia evening', 20, 24)]
BLOCK_COLUMNS = ['DT_Rank', 'Trading_Day', 'Product', 'Block', 'Start', 'End', 'In_Peak', 'Buy', 'Stop', 'Sell_1',
                 'Sell_2', 'Dip_P40', 'Dip_P90', 'Runup_P50', 'Runup_P80', 'Block_Days']


def block_levels(hourly: pd.DataFrame, ref: float, weekend: bool, lookback: int = 30) -> list[dict]:
    """
    Entry and exit levels for each 24 hour block (BLOCKS) from the coin's own behavior in that block on its
    last `lookback` complete days (weekend days for a weekend plan when there are 6 or more), measured from
    the block's opening price:
      Buy     reference x (1 - dip 40th percentile)      the usual dip inside the block
      Stop    reference x (1 - dip 90th percentile)      at least 0.5% under the buy
      Sell 1  reference x (1 + run-up 50th percentile)   the usual high inside the block
      Sell 2  reference x (1 + run-up 80th percentile)   a strong block
    The reference is the latest price; a block that opens away from it shifts by the same percentage.
    """
    if hourly is None or hourly.empty or not ref:
        return []
    hours = hourly.index.hour
    out = []
    for name, a, b in BLOCKS:
        part = hourly[(hours >= a) & (hours < b)]
        groups = part.groupby(part.index.date)
        days = groups.agg(Open=('Open', 'first'), High=('High', 'max'), Low=('Low', 'min'), Bars=('Close', 'size'))
        days = days[(days['Bars'] >= b - a) & (days['Open'] > 0)].iloc[-lookback:]
        same = days[[(pd.Timestamp(d).weekday() >= 5) == weekend for d in days.index]]
        days = same if len(same) >= 6 else days
        if len(days) < 5:
            out.append({'Block': name, 'Start': a, 'End': b, 'Block_Days': int(len(days))})
            continue
        runup = (days['High'] / days['Open'] - 1).clip(lower=0)
        dip = (1 - days['Low'] / days['Open']).clip(lower=0)
        q = {'Dip_P40': float(dip.quantile(.4)), 'Dip_P90': float(dip.quantile(.9)),
             'Runup_P50': float(runup.quantile(.5)), 'Runup_P80': float(runup.quantile(.8))}
        buy = ref * (1 - q['Dip_P40'])
        stop = min(ref * (1 - q['Dip_P90']), buy * 0.995)
        sell1 = max(ref * (1 + q['Runup_P50']), buy * 1.005)
        sell2 = max(ref * (1 + q['Runup_P80']), sell1 * 1.003)
        out.append({'Block': name, 'Start': a, 'End': b, 'Buy': px(buy), 'Stop': px(stop), 'Sell_1': px(sell1),
                    'Sell_2': px(sell2), **{k: round(v, 4) for k, v in q.items()}, 'Block_Days': int(len(days))})
    return out


def day_segments(windows, day: datetime.date) -> list[tuple[int, int]]:
    """A coin's peak windows (hour-of-week start, length in hours) that fall on `day`, as (start hour,
    end hour) runs within 0..24. A window that wraps midnight or the week shows its part on this day."""
    base = day.weekday() * 24
    hot = [False] * 24
    for start, hours in windows or []:
        for k in range(int(hours)):
            how = (int(start) + k) % 168
            if base <= how < base + 24:
                hot[how - base] = True
    runs, begin = [], None
    for h in range(25):
        on = h < 24 and hot[h]
        if on and begin is None:
            begin = h
        elif not on and begin is not None:
            runs.append((begin, h))
            begin = None
    return runs


def blocks_frame(keep: list[dict]) -> pd.DataFrame:
    """Every pick's 24 hour block levels as one table (cip_daytrade_levels_24h.csv)."""
    rows = [{'DT_Rank': r.get('DT_Rank'), 'Trading_Day': r.get('Trading_Day'), 'Product': r.get('Product'), **b}
            for r in keep for b in r.get('_blocks') or []]
    return pd.DataFrame(rows, columns=BLOCK_COLUMNS)


def trading_day(now, flatten: str = '23:55') -> tuple[datetime.date, str, bool]:
    """The trading day a plan is for: today until the flatten time, else tomorrow. Returns (day, label, weekend)."""
    local = pd.Timestamp(now)
    local = local.tz_localize(MARKET_TZ) if local.tzinfo is None else local.tz_convert(MARKET_TZ)
    hh, mm = (int(x) for x in flatten.split(':'))
    if local.hour * 60 + local.minute < hh * 60 + mm:
        day, label = local.date(), 'today'
    else:
        day, label = (local + pd.Timedelta(days=1)).date(), 'tomorrow'
    return day, label, day.weekday() >= 5


def window_text(status: dict) -> str:
    """'now until Wed 12:00 ET (2h left)' / 'Wed 09:00 - 12:00 ET (in 3h)' / ''."""
    state = (status or {}).get('state')
    w = (status or {}).get('window') or {}
    if state == 'in':
        return f"now until {w.get('end', '')} ET ({status['hours_left']}h left)"
    if state == 'next':
        return f"{w.get('start', '')} - {w.get('end', '')[4:]} ET (in {status['hours_until']}h)"
    return ''


def liquidity_points(row: dict) -> float:
    spread = _f(row.get('Spread_Pct'))
    depth = min(_f(row.get('Bid_Depth_2pct')) or 0, _f(row.get('Ask_Depth_2pct')) or 0) \
        if row.get('Bid_Depth_2pct') is not None else None
    if spread is None or depth is None:
        return _steps(_f(row.get('Quote_Volume_24h')), [(100e6, 10), (25e6, 7), (5e6, 4)])
    return (5.0 if spread <= 0.05 else 3.0 if spread <= 0.2 else 1.0 if spread <= 0.5 else 0.0) \
        + (5.0 if depth >= 250_000 else 3.0 if depth >= 50_000 else 1.0 if depth >= 10_000 else 0.0)


def score(row: dict, settings, market: dict | None = None) -> dict:
    """The day trade score parts and collapse warnings for one analyzed coin."""
    market = market or {}
    status = row.get('Peak_Status') or {}
    state = status.get('state')
    until = status.get('hours_until', 999)
    change_4h = _f(row.get('Change_4h'))
    vol_chg = _f(row.get('Volume_Change_24h'))
    parts = {
        'DT_Move': _steps(_f(row.get('Runup_P70')), [(0.10, 25), (0.07, 20), (0.05, 14), (0.03, 8), (0, 3)]),
        'DT_Volume': _steps(_f(row.get('RVOL')), [(4, 15), (2.5, 12), (1.8, 9), (1.3, 5)]),
        'DT_Momentum': (_steps(change_4h, [(0.05, 15), (0.02, 10), (0.000001, 5)]) if change_4h and change_4h > 0
                        else _steps(_f(row.get('Close_Location')), [(0.8, 8), (0.6, 4)])),
        'DT_Peak': 15.0 if state == 'in' else 12.0 if state == 'next' and until <= settings.peak_soon_hours
        else 6.0 if state == 'next' and until <= 6 else 0.0,
        'DT_Setup': round(10 * (_f(row.get('Setup_Score')) or 0) / 40, 1) if row.get('Side') == 'Long' else 0.0,
        'DT_Liquidity': liquidity_points(row),
        'DT_Catalyst': 10.0 if row.get('New_Listing') else 6.0 if vol_chg is not None and vol_chg >= 1.0 else 0.0,
    }

    warnings, penalty = [], 0
    rsi = _f(row.get('RSI_14'))
    if rsi is not None and rsi >= 85:
        warnings.append(f"Overbought (hourly RSI {rsi:.0f}): it can reverse fast; take profits early")
        penalty += 8
    adr, move = _f(row.get('ADR_Pct')), _f(row.get('Change_24h'))
    if move is not None and adr and move >= 2 * adr:
        warnings.append(f"Up {move:+.0%} in 24h, more than two average days: pump-and-fade risk, do not chase")
        penalty += 8
    if row.get('Daily_Trend') == 'Bearish':
        warnings.append("The daily trend is bearish: only a quick bounce trade, no holding")
        penalty += 10
    spread = _f(row.get('Spread_Pct'))
    if spread is not None and spread > settings.max_spread_pct:
        warnings.append(f"Wide spread ({spread:.2f}%): use limit orders only; the spread eats the edge")
        penalty += 8
    depth = row.get('Bid_Depth_2pct')
    if depth is not None and min(_f(depth) or 0, _f(row.get('Ask_Depth_2pct')) or 0) < settings.min_depth_usd:
        warnings.append(f"Thin book (under ${settings.min_depth_usd:,.0f} within 2% of the price): "
                        "size down, a market order will slip")
        penalty += 15
    btc = _f(market.get('BTC_Change_24h'))
    if btc is not None and btc <= -0.05 and row.get('Product') != BTC:
        warnings.append(f"BTC is down {btc:.1%} in 24h: alts usually fall harder in a BTC sell-off")
        penalty += 10

    total = max(0.0, sum(parts.values()) - penalty)
    risk = 'High' if penalty >= 15 or len(warnings) >= 2 else 'Moderate' if warnings else 'Low'
    return {'Day_Trade_Score': round(total, 1), 'DT_Penalty': float(penalty), **parts,
            'Collapse_Risk': risk, 'Warnings': warnings}


def plan(row: dict) -> dict:
    """Buy, cost-remediation add, stop, the four sell targets and the entry style (see module notes)."""
    p0 = _f(row.get('Reference_Price')) or _f(row.get('Close'))
    get = lambda k: max(_f(row.get(k)) or 0.0, 0.0)   # noqa: E731
    if not p0 or row.get('Runup_P70') is None:
        return {}
    # The spacing unit between levels: half an average day's range (crypto has no daily ATR here;
    # the hourly ATR x 4 stands in when there are no complete days)
    atr = (_f(row.get('ADR_Pct')) or 0) * p0 / 2 or (_f(row.get('ATR_14')) or 0) * 4
    buy1 = p0 * (1 - get('Dip_P40'))
    add = min(p0 * (1 - get('Dip_P75')), buy1 - 0.1 * atr)
    stop = min(p0 * (1 - get('Dip_P90')), add - 0.25 * atr)
    targets = [p0 * (1 + get(f'Runup_P{p}')) for p in (50, 70, 85, 95)]
    targets[0] = max(targets[0], buy1 + 0.25 * atr)
    for i in range(1, 4):
        targets[i] = max(targets[i], targets[i - 1] + 0.1 * atr)
    avg = (buy1 + add) / 2
    stop = max(stop, p0 * 0.01)
    resistance = sorted(v for v in (_f(row.get('High_7d')), _f(row.get('High_30d')))
                        if v and targets[0] < v < targets[3])
    out = {'Reference_Price': px(p0), 'Buy_Start': px(buy1), 'Add_Price': px(add), 'Stop_Exit': px(stop),
           'Average_Entry': px(avg), **{f'Sell_Target_{i + 1}': px(t) for i, t in enumerate(targets)},
           'Gain_To_Peak_Pct': round(targets[3] / buy1 - 1, 4),
           'Gain_To_T2_From_Average_Pct': round(targets[1] / avg - 1, 4),
           'Risk_From_Average_Pct': round(1 - stop / avg, 4),
           'Resistance': px(resistance[0]) if resistance else np.nan}
    risk = avg - stop
    out['Reward_Risk'] = round((targets[1] - avg) / risk, 2) if risk > 0 else np.nan
    out.update(entry_style({**row, **out}, out))
    return out


def entry_style(row: dict, plan: dict) -> dict:
    """Full size on a high-conviction bounce, else Scale in (same rules as OSA SIP)."""
    buy1, add, stop = _f(plan.get('Buy_Start')), _f(plan.get('Add_Price')), _f(plan.get('Stop_Exit'))
    if buy1 is None:
        return {'Entry_Style': '', 'Entry_Style_Note': ''}
    score = _f(row.get('Day_Trade_Score')) or 0
    rr = _f(row.get('Reward_Risk'))
    full = (row.get('Collapse_Risk') == 'Low' and score >= 55 and row.get('Daily_Trend') != 'Bearish'
            and (rr is None or rr >= 1.5))
    if full:
        note = (f"High-conviction bounce: take your full planned size at {pstr(buy1)} in one entry, not a scale-in. "
                f"If it loses {pstr(stop)} exit in full and only re-enter lower on a fresh bounce - never add to a loser.")
        return {'Entry_Style': 'Full size', 'Entry_Style_Note': note}
    note = (f"Uncertain bounce: scale in. Buy about a third at {pstr(buy1)}, add about a third at {pstr(add)}, keep a "
            f"third for a flush toward {pstr(stop)}. A small size chunked down lowers your cost per coin - not "
            f"averaging down a full position - and the whole position still exits at {pstr(stop)}.")
    return {'Entry_Style': 'Scale in', 'Entry_Style_Note': note}


def exit_rules(row: dict, day: datetime.date, flatten: str, weekend: bool, weekend_size: float) -> list[str]:
    """Plain exit instructions for the card."""
    rules = [f"EXIT the whole position if it trades below {pstr(row['Stop_Exit'])} - never add below it: "
             f"{pstr(row['Add_Price'])} is the lowest cost-remediation add; past the stop the trade is wrong, not cheaper.",
             f"After Target 2 ({pstr(row['Sell_Target_2'])}) move the stop up to your blended cost "
             f"({pstr(row['Average_Entry'])}): never let a winner turn into a loss."]
    if _f(row.get('Resistance')):
        rules.append(f"Expect sellers near {pstr(row['Resistance'])} (recent high): take profits into it.")
    if row.get('Entry_Window'):
        rules.append(f"Enter only in its peak hours: {row['Entry_Window']}.")
    rules.append(f"It is a day trade: be out by {flatten} ET on {day:%a %b} {day.day}, win or lose.")
    if weekend:
        rules.append(f"Weekend: thinner books - trade {weekend_size:.0%} of your normal size.")
    return rules


def build(rows: list[dict], book_fn, settings, now, log, market: dict | None = None):
    """
    The day trade top list from the analyzed coins. The best 2 x daytrade_top by a first score get their
    Coinbase order book (spread and depth) and are scored again; the best daytrade_top scoring
    daytrade_min_score or more are kept, best first. Returns (keep, day, label, weekend).
    """
    day, label, weekend = trading_day(now, settings.flatten_time)
    pool = []
    for r in rows:
        r = dict(r)
        if _f(r.get('Runup_P70')) is None:   # no complete days to learn levels from
            continue
        r['Reference_Price'] = _f(r.get('Close'))
        r['First_Score'] = score(r, settings, market)['Day_Trade_Score']
        pool.append(r)
    pool.sort(key=lambda r: (-r['First_Score'], r['Product']))
    pool = pool[:max(settings.daytrade_top * 2, settings.daytrade_top)]

    for r in pool:
        if settings.book and book_fn is not None:
            try:
                b = book_fn(r['Product'])
                r.update({'Spread_Pct': _f(b.get('spread_pct')), 'Bid_Depth_2pct': _f(b.get('bid_depth_2pct_usd')),
                          'Ask_Depth_2pct': _f(b.get('ask_depth_2pct_usd'))})
            except Exception as error:   # the plan still works without the book (volume stands in)
                log.warning("%s: no order book: %s", r['Product'], error)
        r['Entry_Window'] = window_text(r.get('Peak_Status'))
        r.update(score(r, settings, market))
        r.update(plan(r))
        r['Exit_Rules'] = exit_rules(r, day, settings.flatten_time, weekend, settings.weekend_size) \
            if r.get('Buy_Start') else []

    keep = [r for r in pool if r.get('Buy_Start') and r['Day_Trade_Score'] >= settings.daytrade_min_score]
    keep.sort(key=lambda r: (-r['Day_Trade_Score'], r['Product']))
    keep = keep[:settings.daytrade_top]
    for i, r in enumerate(keep, 1):
        r['DT_Rank'] = i
        r['Trading_Day'] = day.isoformat()
        peak = day_segments(r.get('_windows'), day)
        for b in r.get('_blocks') or []:
            b['In_Peak'] = any(s < b['End'] and e > b['Start'] for s, e in peak)
        r['Weekend'] = weekend
        r['Size_Factor'] = settings.weekend_size if weekend else 1.0
        log.info("  day trade %2d %-10s score %5.1f  %-9s buy %s / %s  stop %s  targets %s %s %s %s  peak %s  risk %s",
                 i, r['Product'], r['Day_Trade_Score'], r.get('Entry_Style', ''),
                 *(pstr(r[k]) for k in ('Buy_Start', 'Add_Price', 'Stop_Exit', 'Sell_Target_1', 'Sell_Target_2',
                                        'Sell_Target_3', 'Sell_Target_4')),
                 r.get('Entry_Window') or '-', r['Collapse_Risk'])
    return keep, day, label, weekend


CSV_COLUMNS = ['DT_Rank', 'Trading_Day', 'Product', 'Symbol', 'Name', 'Day_Trade_Score', 'Collapse_Risk',
               'Reference_Price', 'Entry_Style', 'Entry_Style_Note', 'Buy_Start', 'Add_Price', 'Stop_Exit',
               'Average_Entry', 'Sell_Target_1', 'Sell_Target_2', 'Sell_Target_3', 'Sell_Target_4',
               'Gain_To_Peak_Pct', 'Gain_To_T2_From_Average_Pct', 'Risk_From_Average_Pct', 'Reward_Risk',
               'Resistance', 'Warnings', 'Exit_Rules',
               # peak hours: the trader enters only inside the window
               'Entry_Window', 'Peak_State', 'Peak_Start_How', 'Peak_End_How', 'Peak_Hours_Left', 'Peak_Hours_Until',
               'Weekend', 'Size_Factor',
               'Close', 'Change_1h', 'Change_4h', 'Change_24h', 'RVOL', 'Quote_Volume_24h', 'Volume_Rank', 'ATR_Pct', 'ADR_Pct',
               'RSI_14', 'Spread_Pct', 'Bid_Depth_2pct', 'Ask_Depth_2pct',
               'Runup_P50', 'Runup_P70', 'Runup_P85', 'Runup_P95', 'Dip_P40', 'Dip_P75', 'Dip_P90', 'Profile_Days',
               'Reasons', 'DT_Move', 'DT_Volume', 'DT_Momentum', 'DT_Peak', 'DT_Setup', 'DT_Liquidity',
               'DT_Catalyst', 'DT_Penalty', 'Direction', 'Daily_Trend', 'ATR_14', 'Candles_Source']


def to_frame(keep: list[dict]) -> pd.DataFrame:
    """The list as a table for the CSV file (lists joined with '; ', the peak window flattened)."""
    rows = []
    for r in keep:
        status = r.get('Peak_Status') or {}
        w = status.get('window') or {}
        flat = {**r, 'Peak_State': status.get('state', 'none'), 'Peak_Start_How': w.get('start_how'),
                'Peak_End_How': w.get('end_how'), 'Peak_Hours_Left': status.get('hours_left'),
                'Peak_Hours_Until': status.get('hours_until')}
        rows.append({k: ('; '.join(v) if isinstance(v, list) else v) for k, v in flat.items() if k in CSV_COLUMNS})
    return pd.DataFrame(rows, columns=CSV_COLUMNS)
