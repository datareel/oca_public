# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
Validation backtest of a past day trade top 10 (as OSA SIP's, adapted to 24/7 crypto).

For a chosen trading day (a US Eastern calendar day), this re-opens the day trade list that was made
for that day and replays what a fixed dollar trade in each pick would have done on the day's own bars,
the way the Coinbase trader trades it (broker/strategy.py, from what the list knew when it was made):

  - entries only inside the pick's entry window (its peak hours), in the trader's entry mode: full (one
    buy at the start position), scale_in (thirds at the start, the add price and a flush level) or bottom
    (one buy at the add price)
  - the trader's exit mode: ladder (a quarter at each target, stop to cost after Target 2), split (half
    at Targets 1 and 2, stop to cost after Target 1) or target1 (everything at Target 1); exit
    everything at the stop
  - flatten whatever is left at the daily flatten time (23:55 ET)
  - the trader's fees (trading/trade_settings.json): maker on the buys and targets, taker plus slippage
    on the stop and the flatten

It also replays each pick's 24 hour block levels (cip_daytrade_levels_24h.csv of the same run): in each
block of the day, buy at the block's buy, sell half at sell 1 and half at sell 2, exit at the stop, and
close at the block's end. Those levels are measured from the run's price, so a block that starts after
the list was made has them shifted by the block's opening price, as the summary page says to do.

Only bars after the list was made are used, so the replay never "knows" how the day began. The list is
the newest one for the day made at or before the cutoff (default 00:30 ET, the first runs of the day),
else the earliest one made for it.

Within a bar the replay is deliberately pessimistic: a bar that touches both the stop and a target
counts as the stop. Fills are at the plan price, or the bar's open when it gapped through it.

Each pick's result goes to a per-day CSV and report, and to the learning databases
(validation/learning.jsonl for the day plans, validation/learning_blocks.jsonl for the blocks) with
the features the model used, so the confidence model can see what worked. Validating a day again
replaces that day's records.

Not financial advice: an estimate of what the plan would have done on past bars; bars can miss the exact
high and low, and the trader's 5 minute reads (which can change its modes during the day) are not replayed.
"""

from __future__ import annotations

import datetime
import json
import logging
import math
import re
from dataclasses import dataclass, field

import pandas as pd

from .config import Paths
from .daytrade import MARKET_TZ
from .storage import atomic_write_text

log = logging.getLogger('oca_cip.validate')

LEARNING_DB = 'learning.jsonl'
BLOCKS_DB = 'learning_blocks.jsonl'
WIN = 0.002            # a net result above +0.2% counts as a win
# Features saved for the confidence model (what the model predicted)
FEATURE_COLUMNS = ['Day_Trade_Score', 'Collapse_Risk', 'Warning_Count', 'RVOL', 'ATR_Pct', 'Runup_P70',
                   'Gain_To_Peak_Pct', 'Reward_Risk', 'Peak_State', 'Weekend', 'Entry_Style', 'Spread_Pct',
                   'Change_24h']
RESULT_COLUMNS = ['DT_Rank', 'Trading_Day', 'Product', 'Day_Trade_Score', 'Collapse_Risk', 'Entry_Style',
                  'Outcome', 'Net_Pct', 'Net_Dollars', 'Fees', 'Invested', 'Entry_Mode', 'Exit_Mode', 'Average_Entry', 'Exit_Reason', 'Targets_Hit',
                  'Max_Up_Pct', 'Max_Down_Pct', 'Reference_Price', 'Buy_Start', 'Add_Price', 'Stop_Exit',
                  'Sell_Target_1', 'Sell_Target_4', 'Entry_Window', 'Day_Open', 'Day_High', 'Day_Low', 'Day_Close',
                  'Bars', 'Why', 'Predicted_Peak_Pct', 'Hit_Target_1', 'Stopped', 'Entered']
BLOCK_RESULT_COLUMNS = ['DT_Rank', 'Trading_Day', 'Product', 'Block', 'Start', 'End', 'In_Peak', 'Shift', 'Buy',
                        'Stop', 'Sell_1', 'Sell_2', 'Outcome', 'Net_Pct', 'Net_Dollars', 'Fees', 'Invested', 'Targets_Hit',
                        'Exit_Reason', 'Entered', 'Stopped']
STAMP_RE = re.compile(r'_(\d{8})_(\d{6})\.csv(\.gz)?$')   # the run time in an archived file name (oca_archive.sh
                                                         # gzips the older ones)


def _f(value):
    try:
        v = float(value)
    except (TypeError, ValueError):
        return None
    return None if math.isnan(v) or math.isinf(v) else v


def _local_index(bars: pd.DataFrame) -> pd.DataFrame:
    idx = bars.index
    idx = idx.tz_localize(MARKET_TZ) if idx.tz is None else idx.tz_convert(MARKET_TZ)
    return bars.set_axis(idx).sort_index()


def day_bars(bars: pd.DataFrame, day: datetime.date, after=None, flatten: str = '23:55') -> pd.DataFrame:
    """The bars of `day` (US Eastern) that start at or after `after` (the list's run time) and before the
    flatten time, in order."""
    if bars is None or bars.empty:
        return pd.DataFrame()
    bars = _local_index(bars)
    hh, mm = (int(x) for x in flatten.split(':'))
    start = pd.Timestamp(day).tz_localize(MARKET_TZ)
    end = start + pd.Timedelta(hours=hh, minutes=mm)
    if after is not None:
        after = pd.Timestamp(after)
        after = after.tz_localize(MARKET_TZ) if after.tzinfo is None else after.tz_convert(MARKET_TZ)
        start = max(start, after.floor('5min'))
    return bars[(bars.index >= start) & (bars.index < end)]


def in_window(ts: pd.Timestamp, start_how, end_how) -> bool:
    """Whether a bar's hour of the week falls in [start_how, end_how), wrapping the week. No window
    (missing values) allows every hour."""
    s, e = _f(start_how), _f(end_how)
    if s is None or e is None:
        return True
    how = ts.dayofweek * 24 + ts.hour
    s, e = int(s), int(e)
    return s <= how < e if s < e else (how >= s or how < e)


def simulate(plan: dict, bars: pd.DataFrame, notional: float = 1000.0, window=None, fees=None) -> dict:
    """
    Runs a plan against bars. Returns the fills, exits and P&L.
    plan: Buy_Start, Add_Price (optional), Stop_Exit and the targets (Sell_Target_1..4, or Targets as a list).
    Optional: Legs (the buy prices, the money split evenly; else half at the start price and half at the add
    price, or all at the start price when there is no add) and Breakeven_After (the target after which the stop
    moves to the blended cost, default 2; 0 never). window: (start_how, end_how) - entries only inside it.
    fees: (maker %, taker %, slippage %) - buys and targets are limit orders (maker); the stop and the flatten
    pay the taker fee and fill the slippage worse; the break-even stop then covers the round trip. None: no fees.
    """
    buy1, buy2 = _f(plan.get('Buy_Start')), _f(plan.get('Add_Price'))
    stop = _f(plan.get('Stop_Exit'))
    maker, taker, slip = ((f / 100 for f in fees) if fees else (0.0, 0.0, 0.0))
    be_after = int(_f(plan.get('Breakeven_After')) if _f(plan.get('Breakeven_After')) is not None else 2)
    targets = plan.get('Targets') or [_f(plan.get(f'Sell_Target_{i}')) for i in range(1, 5)]
    targets = [t for t in (_f(t) for t in targets) if t is not None]
    out = {'Entered': False, 'Stopped': False, 'Invested': 0.0, 'Average_Entry': None, 'Net_Dollars': 0.0, 'Fees': 0.0,
           'Net_Pct': None, 'Exit_Reason': 'no bars', 'Targets_Hit': 0, 'Max_Up_Pct': None, 'Max_Down_Pct': None,
           'Day_Open': None, 'Day_High': None, 'Day_Low': None, 'Day_Close': None, 'Bars': 0}
    if bars is None or bars.empty or buy1 is None or stop is None or not targets:
        return out
    bars = _local_index(bars)
    out.update({'Day_Open': float(bars.iloc[0]['Open']), 'Day_High': float(bars['High'].max()),
                'Day_Low': float(bars['Low'].min()), 'Day_Close': float(bars.iloc[-1]['Close']), 'Bars': len(bars)})
    prices = [p for p in (_f(x) for x in plan.get('Legs') or []) if p is not None]
    if prices:
        legs = [[p, notional / len(prices)] for p in prices]
    else:
        legs = [[buy1, notional / 2], [buy2, notional / 2]] if buy2 is not None else [[buy1, notional]]
    share = 1 / len(targets)
    coins = cost = proceeds = position = fee = 0.0
    hits, stopped, reason = 0, False, None
    remaining = list(targets)
    for ts, bar in bars.iterrows():
        low, high, bopen = float(bar['Low']), float(bar['High']), float(bar['Open'])
        if window is None or in_window(ts, *window):
            for leg in legs:
                if leg[0] is not None and low <= leg[0]:
                    fill = min(leg[0], bopen)
                    qty = leg[1] / fill
                    coins, cost, position = coins + qty, cost + leg[1], position + qty
                    fee += leg[1] * maker
                    leg[0] = None
        if position <= 0:
            continue
        avg = cost / coins
        if low <= stop:                 # pessimistic: the stop first, even if the bar also tags a target
            value = min(stop, bopen) * (1 - slip) * position
            proceeds, fee = proceeds + value, fee + value * taker
            position, stopped = 0.0, True
            reason = f"stopped at {stop:.6g}"
            break
        while remaining and high >= remaining[0]:
            target = remaining.pop(0)
            sell = min(position, coins * share)
            proceeds, fee = proceeds + target * sell, fee + target * sell * maker
            position -= sell
            hits += 1
            if be_after and hits >= be_after:
                stop = max(stop, avg * (1 + maker + taker))   # break-even stop (fees included)
        if position <= 1e-12 and coins:
            position = 0.0
            reason = f"hit all {hits} targets"
            break
    if position > 0:                    # flatten what is left
        close = float(bars.iloc[-1]['Close'])
        value = close * (1 - slip) * position
        proceeds, fee = proceeds + value, fee + value * taker
        reason = (f"{hits} target(s), rest flattened at {close:.6g}" if hits else f"flattened at {close:.6g}")
    avg = cost / coins if coins else None
    net = proceeds - cost - fee
    out.update({'Entered': coins > 0, 'Stopped': stopped, 'Invested': round(cost, 2), 'Fees': round(fee, 2),
                'Average_Entry': avg, 'Net_Dollars': round(net, 2) if coins else 0.0,
                'Net_Pct': round(net / cost, 4) if cost else None, 'Targets_Hit': hits,
                'Exit_Reason': reason or 'never dipped to the start price in the entry window',
                'Max_Up_Pct': round(out['Day_High'] / avg - 1, 4) if avg else None,
                'Max_Down_Pct': round(out['Day_Low'] / avg - 1, 4) if avg else None})
    return out


def trader_plan(pick: dict, settings) -> dict:
    """The pick as the Coinbase trader would trade it (broker/strategy.py), from what the list knew when it was
    made (the 5 minute reads of the day are not replayed): the entry mode's buy chunks, the exit mode's targets
    and the break-even stop after Target 1 (split) or Target 2 (ladder)."""
    from oca_trader import strategy
    entry = strategy.entry_mode(pick)
    exit_ = strategy.exit_mode(pick, settings.split_min_reward_risk, settings.ladder_min_reward_risk)
    legs = strategy.buy_levels(pick, entry)
    return {**pick, 'Legs': legs, 'Targets': strategy.targets(pick, exit_),
            'Breakeven_After': {strategy.SPLIT: 1, strategy.LADDER: 2}.get(exit_, 0),
            'Entry_Mode': entry, 'Exit_Mode': exit_}


def trade_settings(paths: Paths):
    """The trader's settings (fees, exit modes): trading/trade_settings.json, else the defaults."""
    from oca_trader.settings import TradeConfigError, TradeSettings
    try:
        return TradeSettings.load(paths.root / 'trading' / 'trade_settings.json')
    except TradeConfigError as error:
        log.warning("trade settings: %s; using the defaults", error)
        return TradeSettings()


def fee_rates(settings) -> tuple[float, float, float]:
    return settings.maker_fee_pct, settings.taker_fee_pct, settings.slippage_pct


def classify(sim: dict, targets: int = 4) -> tuple[str, str]:
    """(outcome, why) from a simulation result."""
    if not sim['Entered']:
        return 'No entry', 'The price never dipped to the start position in the entry window, so no trade was taken'
    net, hits = sim['Net_Pct'], sim['Targets_Hit']
    if sim['Stopped']:
        return 'Loss (stopped)', f"Stopped out for {net:+.1%} after {hits} target(s)"
    if net is None:
        return 'No result', sim['Exit_Reason']
    if net > WIN:
        peak = 'hit every target' if hits >= targets else f"hit {hits} of {targets} targets" if hits else 'closed in profit'
        return 'Win', f"{peak}, {net:+.1%} on the money invested"
    if net < -WIN:
        return 'Loss', f"flattened down {net:+.1%} ({hits} target(s) hit)"
    return 'Breakeven', f"about flat ({net:+.1%})"


def _run_stamp(path) -> datetime.datetime | None:
    m = STAMP_RE.search(path.name)
    if not m:
        return None
    try:
        return datetime.datetime.strptime(m.group(1) + m.group(2), '%Y%m%d%H%M%S')
    except ValueError:
        return None


def _archived(paths: Paths, kind: str, day: datetime.date) -> list:
    """Archived files of `kind` stamped on `day` or the day before (archive and archive/history)."""
    out = []
    for d in (day - datetime.timedelta(days=1), day):
        for folder in (paths.archive, paths.archive / 'history'):
            out += list(folder.glob(f'{kind}_{d:%Y%m%d}_*.csv')) + list(folder.glob(f'{kind}_{d:%Y%m%d}_*.csv.gz'))
    return sorted(out, key=lambda p: p.name)


def find_list_for_day(paths: Paths, day: datetime.date, cutoff: str = '00:30'):
    """
    (list, run time, levels) for `day`: the newest day trade list made for it (Trading_Day) at or before
    the cutoff time that day, else the earliest one made for it, with its run's 24 hour block levels
    (an empty frame when that run has none). None when no list was made for the day.
    """
    hh, mm = (int(x) for x in cutoff.split(':'))
    limit = datetime.datetime.combine(day, datetime.time(hh, mm))
    found = []
    for path in _archived(paths, 'cip_daytrade_top10', day):
        stamp = _run_stamp(path)
        if stamp is None:
            continue
        try:
            df = pd.read_csv(path, dtype={'Product': str}, float_precision='round_trip')
        except Exception:
            continue
        if 'Trading_Day' in df.columns and (df['Trading_Day'].astype(str) == day.isoformat()).any():
            found.append((stamp, path, df[df['Trading_Day'].astype(str) == day.isoformat()].reset_index(drop=True)))
    if not found:
        return None
    before = [f for f in found if f[0] <= limit]
    stamp, path, picks = max(before, key=lambda f: f[0]) if before else min(found, key=lambda f: f[0])
    levels = pd.DataFrame()
    blocks = path.with_name(path.name.replace('cip_daytrade_top10_', 'cip_daytrade_levels_24h_'))
    names = [blocks.name, blocks.name[:-3] if blocks.name.endswith('.gz') else blocks.name + '.gz']
    candidates = [blocks.parent / n for n in names] + [d / n for d in (paths.archive, paths.archive / 'history')
                                                        for n in names]
    for p in candidates:
        if p.exists():
            try:
                levels = pd.read_csv(p, dtype={'Product': str}, float_precision='round_trip')
            except Exception:
                pass
            break
    return picks, stamp, levels


def replace_learning(path, day: datetime.date, records: list[dict]) -> None:
    """Writes `records` for `day` to a learning database, replacing any earlier records of that day."""
    path.parent.mkdir(parents=True, exist_ok=True)
    keep = []
    if path.exists():
        for line in path.read_text(encoding='utf-8').splitlines():
            try:
                if json.loads(line).get('trading_day') != day.isoformat():
                    keep.append(line)
            except json.JSONDecodeError:
                continue
    atomic_write_text(path, ''.join(f'{line}\n' for line in keep)
                      + ''.join(json.dumps(r, default=str) + '\n' for r in records))


@dataclass
class ValidationResult:
    trading_day: datetime.date
    list_time: datetime.datetime | None = None
    rows: list = field(default_factory=list)
    blocks: list = field(default_factory=list)
    missing: list = field(default_factory=list)


def validate_block(pick: dict, blk: dict, bars: pd.DataFrame, list_time, notional: float, fees=None) -> dict | None:
    """One pick's levels for one block of the day, replayed on that block's bars after the list was made."""
    a, b = int(blk['Start']), int(blk['End'])
    hours = bars.index.hour
    part = bars[(hours >= a) & (hours < b)]
    if part.empty or _f(blk.get('Buy')) is None:
        return None
    ref = _f(pick.get('Reference_Price'))
    started = part.index[0] > pd.Timestamp(list_time).tz_localize(MARKET_TZ) + pd.Timedelta(minutes=5)
    shift = float(part.iloc[0]['Open']) / ref if started and ref else 1.0
    lv = {k: _f(blk.get(k)) * shift for k in ('Buy', 'Stop', 'Sell_1', 'Sell_2')}
    sim = simulate({'Buy_Start': lv['Buy'], 'Stop_Exit': lv['Stop'], 'Targets': [lv['Sell_1'], lv['Sell_2']]},
                   part, notional, fees=fees)
    outcome, _ = classify(sim, 2)
    return {'DT_Rank': pick.get('DT_Rank'), 'Trading_Day': pick.get('Trading_Day'), 'Product': pick.get('Product'),
            'Block': blk['Block'], 'Start': a, 'End': b, 'In_Peak': bool(blk.get('In_Peak') in (True, 'True', 1)),
            'Shift': round(shift, 4), **{k: round(v, 10) for k, v in lv.items()}, 'Outcome': outcome,
            **{k: sim[k] for k in ('Net_Pct', 'Net_Dollars', 'Fees', 'Invested', 'Targets_Hit', 'Exit_Reason', 'Entered',
                                  'Stopped')}}


def validate_day(paths: Paths, provider, day: datetime.date, now, notional: float = 1000.0,
                 cutoff: str = '00:30', flatten: str = '23:55') -> ValidationResult:
    """Validates the day trade list (and its 24 hour block levels) for one trading day."""
    result = ValidationResult(trading_day=day)
    found = find_list_for_day(paths, day, cutoff)
    if found is None:
        log.error("no day trade list found for %s", day)
        return result
    picks, list_time, levels = found
    result.list_time = list_time
    log.info("validating %d picks for %s from the list made %s", len(picks), day, list_time)

    settings = trade_settings(paths)
    fees = fee_rates(settings)
    records, block_records = [], []
    for pick in picks.to_dict(orient='records'):
        product = str(pick['Product'])
        try:
            raw = provider.intraday(product, day, now)
            if raw.empty or len(raw) < 100:      # 5 minute bars missing (an older day on Kraken): hourly
                raw = provider.intraday(product, day, now, 'ONE_HOUR')
        except Exception as error:
            log.warning("%s: no bars for %s: %s", product, day, error)
            result.missing.append(product)
            continue
        bars = day_bars(raw, day, list_time, flatten)
        if bars.empty:
            result.missing.append(product)
            continue
        size = notional * (_f(pick.get('Size_Factor')) or 1.0)
        window = (pick.get('Peak_Start_How'), pick.get('Peak_End_How'))
        traded = trader_plan(pick, settings)
        sim = simulate(traded, bars, size, window, fees)
        outcome, why = classify(sim, len(traded['Targets']) or 4)
        row = {'DT_Rank': pick.get('DT_Rank'), 'Trading_Day': day.isoformat(), 'Product': product,
               'Day_Trade_Score': _f(pick.get('Day_Trade_Score')), 'Collapse_Risk': pick.get('Collapse_Risk'),
               'Entry_Style': pick.get('Entry_Style'), 'Outcome': outcome, 'Why': why,
               'Predicted_Peak_Pct': _f(pick.get('Gain_To_Peak_Pct')), 'Hit_Target_1': bool(sim['Targets_Hit'] >= 1),
               'Entry_Window': pick.get('Entry_Window') if isinstance(pick.get('Entry_Window'), str) else '',
               'Entry_Mode': traded['Entry_Mode'], 'Exit_Mode': traded['Exit_Mode'],
               **{k: _f(pick.get(k)) for k in ('Reference_Price', 'Buy_Start', 'Add_Price', 'Stop_Exit',
                                               'Sell_Target_1', 'Sell_Target_4')},
               **sim}
        result.rows.append(row)
        feature = {k: pick.get(k) for k in FEATURE_COLUMNS}
        warnings = pick.get('Warnings')
        feature['Warning_Count'] = len(str(warnings).split('; ')) if isinstance(warnings, str) and warnings else 0
        records.append({'trading_day': day.isoformat(), 'product': product, 'rank': pick.get('DT_Rank'),
                        'features': feature, 'outcome': outcome, 'net_pct': sim['Net_Pct'],
                        'net_dollars': sim['Net_Dollars'], 'fees': sim['Fees'], 'targets_hit': sim['Targets_Hit'],
                        'entry_mode': traded['Entry_Mode'], 'exit_mode': traded['Exit_Mode'],
                        'stopped': sim['Stopped'], 'entered': sim['Entered'], 'why': why,
                        'predicted_score': _f(pick.get('Day_Trade_Score')), 'notional': size})
        log.info("  %-10s rank %s  %-14s %+6.2f%%  %s", product, pick.get('DT_Rank'), outcome,
                 100 * (sim['Net_Pct'] or 0), why)

        if not levels.empty:
            for blk in levels[levels['Product'] == product].to_dict(orient='records'):
                b = validate_block(pick, blk, bars, list_time, size, fees)
                if b is None:
                    continue
                result.blocks.append(b)
                block_records.append({'trading_day': day.isoformat(), 'product': product, 'block': b['Block'],
                                      'in_peak': b['In_Peak'], 'outcome': b['Outcome'], 'net_pct': b['Net_Pct'],
                                      'net_dollars': b['Net_Dollars'], 'entered': b['Entered'],
                                      'stopped': b['Stopped'], 'weekend': bool(feature.get('Weekend') in (True, 'True'))})

    if records:
        replace_learning(paths.validation / LEARNING_DB, day, records)
    if block_records:
        replace_learning(paths.validation / BLOCKS_DB, day, block_records)
    return result


def summary(rows: list[dict]) -> dict:
    """Totals: picks traded, win rate, total P&L and the return on the money invested."""
    taken = [r for r in rows if r['Entered']]
    wins = [r for r in taken if (r['Net_Pct'] or 0) > WIN]
    losses = [r for r in taken if (r['Net_Pct'] or 0) <= WIN]
    net = sum(r['Net_Dollars'] or 0 for r in taken)
    cost = sum(r.get('Invested') or 0 for r in taken)
    return {'picks': len(rows), 'taken': len(taken), 'wins': len(wins),
            'fees': round(sum(r.get('Fees') or 0 for r in taken), 2),
            'win_rate': len(wins) / len(taken) if taken else None,
            'net_dollars': round(net, 2), 'net_pct': round(net / cost, 4) if cost else None,
            'avg_win': round(sum(r['Net_Pct'] for r in wins) / len(wins), 4) if wins else None,
            'avg_loss': round(sum(r['Net_Pct'] or 0 for r in losses) / len(losses), 4) if losses else None}


def block_summary(blocks: list[dict]) -> list[dict]:
    """Per block of the day: trades taken, win rate and net dollars, in time order."""
    out = {}
    for b in blocks:
        out.setdefault((b['Start'], b['End'], b['Block']), []).append(b)
    return [{'Block': name, 'Start': start, 'End': end, **summary(rows)}
            for (start, end, name), rows in sorted(out.items())]
