# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
One OCA CIP run: screen every Coinbase coin, analyze the most active, build the day trade top 10 timed
to each coin's peak hours, and write every output.

Files under ~/oca_data/screeners/cip:
  reports/cip_report.html / .inc.html          the coins in play page (stand-alone / include fragment)
  reports/cip_daytrade_top10.csv               the day trade top 10 with levels and peak windows (read by the trader)
  reports/cip_daytrade_levels_24h.csv          each pick's buy, stop and sell levels for every block of the 24 hour day
  reports/cip_candidates.csv                   every analyzed coin of the last run, best first
  reports/cip_gainers_<1h|4h|24h>.csv/.inc.html  gainers over each window, biggest first
  reports/cip_peak_hours.inc.html              the market peak-hours heatmap and windows
  reports/cip_peak_hours.csv                   the market hour-of-week profile behind it
  reports/cip_market.json                      session, BTC 24h, Fear & Greed and the market peak window
  reports/archive/cip_<kind>_<stamp>.*         the report, candidates, day trade list and universe of each run
  watchlists/cip_daytrade_top10.txt            watch list of the day trade coins (# NAME: and # PROC:YES lines)
  watchlists/archive/...                       earlier watch lists (# PROC:NO)
  css/oca_cip.css                              the page stylesheet
"""

from __future__ import annotations

import datetime
import json
import logging
import re
from dataclasses import dataclass, field

import pandas as pd

from . import daytrade
from .config import FILE_STAMP_FORMAT, TIMESTAMP_FORMAT, Paths, Settings, import_market_data
from .htmlkit import CSS_FILE, clean_for_json, standalone_page, stylesheet_text
from .indicators import calculate_indicators
from .logsetup import ticker_logger
from .marketdata import MARKET_TZ, DataError, daily_bars
from .report import DESCRIPTION, TITLE, render_gainers, render_peak_hours, render_report
from .signals import measure, plan, pstr, reasons, score
from .storage import atomic_write_csv, atomic_write_text, prune_runs
from .universe import build_universe, gainers, universe_gainers

log = logging.getLogger('oca_cip.pipeline')

REPORT = 'cip_report'
DAYTRADE_WATCHLIST = 'cip_daytrade_top10.txt'
LEAD_COLUMNS = ['Product', 'CIP_Score', 'Action', 'Direction', 'Side', 'Close', 'Change_1h', 'Change_4h',
                'Change_24h', 'RVOL', 'ATR_Pct', 'RSI_14', 'ADX_14', 'Peak_Text', 'Entry', 'Stop', 'Target_1',
                'Target_2', 'Reasons', 'Activity_Score', 'Setup_Score', 'Direction_Score']
DROP_FROM_CSV = ['Peak_Status', 'Warnings', 'Exit_Rules', '_windows', '_closes', '_blocks']


@dataclass
class RunResult:
    stamp: str
    generated: str
    results: pd.DataFrame = field(default_factory=pd.DataFrame)
    universe: pd.DataFrame = field(default_factory=pd.DataFrame)
    failed: dict = field(default_factory=dict)
    report_html: object = None
    daytrade: list = field(default_factory=list)
    daytrade_watchlist: object = None
    market: dict = field(default_factory=dict)


def analyze_coin(product: str, provider, settings: Settings, snap: dict, now) -> tuple[dict, pd.DataFrame]:
    """Measures and scores one coin. Returns (row, peak-hour profile). Raises DataError without enough history."""
    oca_market = import_market_data()
    clog = ticker_logger(product)
    h = provider.hourly(product, settings.hourly_days)
    if h is None or len(h) < settings.min_bars:
        raise DataError(f"only {0 if h is None else len(h)} hourly bars, need at least {settings.min_bars}")
    source = h.attrs.get('source', '')
    h = calculate_indicators(h, intraday=True)   # VWAP resets every US Eastern day
    daily = daily_bars(h)
    candles = h.reset_index().rename(columns={'Time': 'start', 'Open': 'open', 'High': 'high', 'Low': 'low',
                                              'Close': 'close', 'Volume': 'volume'})
    profile = oca_market.peak_hours.build_profile(candles)
    windows = oca_market.peak_hours.peak_windows(profile, threshold=settings.peak_threshold)
    status = oca_market.peak_hours.window_status(windows, now)

    forming = h.index[-1] + pd.Timedelta(hours=1) > pd.Timestamp(now)
    m = measure(h, daily, snap, settings, forming=bool(forming))
    m['Peak_Status'] = status
    s = score(m, settings)
    row = {'Product': product, **m, **s, **plan(m, s, settings), 'Reasons': reasons(m, s, settings),
           **daytrade.daily_profile(daily, settings.daytrade_lookback),
           'Peak_Text': daytrade.window_text(status), 'Candles_Source': source,
           'Pre_Score': snap.get('Pre_Score', float('nan')),
           'Volume_Rank': snap.get('Volume_Rank', float('nan')),
           # for the summary timeline and the card's price chart (not written to the CSV files)
           '_windows': [(int(w['start_how']), int(w['hours'])) for w in windows.to_dict(orient='records')],
           '_closes': [(str(t), float(c)) for t, c in h['Close'].tail(48).items()],
           '_blocks': daytrade.block_levels(h, float(h['Close'].iloc[-1]),
                                            daytrade.trading_day(now, settings.flatten_time)[2],
                                            settings.daytrade_lookback)}
    clog.info("CIP score %.0f, %s %s, volume %.1fx, 24h %+.1f%%, peak %s", row['CIP_Score'], row['Direction'],
              row['Action'], row['RVOL'] if row['RVOL'] == row['RVOL'] else 0, 100 * (row['Change_24h'] or 0),
              row['Peak_Text'] or '-')
    return row, profile


def order_columns(frame: pd.DataFrame) -> pd.DataFrame:
    lead = [c for c in LEAD_COLUMNS if c in frame.columns]
    return frame[lead + [c for c in frame.columns if c not in lead]]


def replace_watchlist(paths: Paths, file_name: str, body: list[str]) -> object:
    """Writes watchlists/<file_name>; the previous list moves to watchlists/archive with # PROC:NO."""
    current = paths.watchlists / file_name
    if current.exists():
        old = current.read_text(encoding='utf-8')
        m = re.search(r'^# STAMP:(\S+)', old, re.MULTILINE)
        old_stamp = m.group(1) if m else datetime.datetime.fromtimestamp(current.stat().st_mtime).strftime(
            FILE_STAMP_FORMAT)
        atomic_write_text(paths.watchlists / 'archive' / f"{current.stem}_{old_stamp}.txt",
                          old.replace('# PROC:YES', '# PROC:NO'))
    return atomic_write_text(current, '\n'.join(body) + '\n')


def write_daytrade_watchlist(paths: Paths, keep: list[dict], day, stamp: str) -> object:
    lines = [f"# NAME:CIP Day Trade Top 10 {day:%Y-%m-%d}", '# PROC:YES', f"# STAMP:{stamp}",
             '# Written by oca_cip_analyzer.py. Not financial advice.']
    lines += [f"{r['Product']}  # buy {pstr(r['Buy_Start'])} / add {pstr(r['Add_Price'])}, stop {pstr(r['Stop_Exit'])}, "
              f"targets {' '.join(pstr(r[f'Sell_Target_{i}']) for i in range(1, 5))}"
              f"{', peak ' + r['Entry_Window'] if r.get('Entry_Window') else ''}" for r in keep]
    return replace_watchlist(paths, DAYTRADE_WATCHLIST, lines)


def market_state(provider, rows: list[dict], profile: pd.DataFrame, settings: Settings, now) -> dict:
    """The market regime: session now, BTC 24h change, Fear & Greed, and the market's peak window."""
    oca_market = import_market_data()
    out = {'Session': oca_market.sessions.primary_session(now),
           'Sessions': oca_market.sessions.sessions_at(now)}
    btc = next((r for r in rows if r['Product'] == daytrade.BTC), None)
    if btc:
        out['BTC_Change_24h'] = btc.get('Change_24h')
        out['BTC_Price'] = btc.get('Close')
    try:
        out['Fear_Greed'] = provider.fear_greed()
    except Exception as error:   # sentiment is context only
        log.warning("Fear & Greed unavailable: %s", error)
        out['Fear_Greed'] = None
    windows = oca_market.peak_hours.peak_windows(profile, threshold=settings.peak_threshold)
    status = oca_market.peak_hours.window_status(windows, now)
    out['Market_Peak'] = daytrade.window_text(status) or 'none above the threshold'
    out['Market_Peak_Status'] = status
    out['Market_Windows'] = windows
    return out


def run(products: list[str], settings: Settings, paths: Paths, provider, now: datetime.datetime | None = None
        ) -> RunResult:
    oca_market = import_market_data()
    now = pd.Timestamp(now) if now is not None else pd.Timestamp.now(tz=MARKET_TZ)
    now = now.tz_localize(MARKET_TZ) if now.tzinfo is None else now.tz_convert(MARKET_TZ)
    result = RunResult(stamp=now.strftime(FILE_STAMP_FORMAT), generated=now.strftime(TIMESTAMP_FORMAT))
    paths.create()
    atomic_write_text(paths.css / CSS_FILE, stylesheet_text())

    try:
        snapshot = provider.snapshot()
    except Exception as error:
        log.error("no snapshot from any source: %s", error)
        snapshot = pd.DataFrame()
    universe = build_universe(snapshot, settings)
    result.universe = universe
    snaps = {r['Product']: r for r in universe.to_dict(orient='records')} if not universe.empty else {}
    if not snapshot.empty:   # requested coins outside the floors still get their snapshot row
        for r in snapshot.to_dict(orient='records'):
            snaps.setdefault(r['product_id'], r)
    picks = universe['Product'].head(settings.candidates).tolist() if not universe.empty else []
    symbols = list(dict.fromkeys(list(products) + list(settings.always) + picks))
    source = str(universe['source'].iloc[0]) if not universe.empty and 'source' in universe else 'none'
    log.info("run %s: %d coins pass the screen (%s), analyzing %d", result.stamp, len(universe), source, len(symbols))

    rows, profiles = [], []
    for product in symbols:
        try:
            row, profile = analyze_coin(product, provider, settings, snaps.get(product, {}), now)
            rows.append(row)
            profiles.append(profile)
        except DataError as error:
            result.failed[product] = str(error)
            log.error("%s: skipped - %s", product, error)
        except Exception as error:   # one bad coin never stops the run
            result.failed[product] = f"{type(error).__name__}: {error}"
            log.exception("%s: failed", product)
    if not rows:
        log.error("no coin could be analyzed")
        return result

    profile = oca_market.peak_hours.market_profile(profiles)
    market = market_state(provider, rows, profile, settings, now)
    result.market = market
    results = order_columns(pd.DataFrame(rows).sort_values(['CIP_Score', 'Product'], ascending=[False, True]))
    result.results = results.reset_index(drop=True)

    daytrades, day, label, weekend = daytrade.build(rows, provider.book if settings.book else None, settings,
                                                    now, log, market)
    result.daytrade = daytrades
    dt_frame = daytrade.to_frame(daytrades)
    atomic_write_csv(dt_frame, paths.reports / 'cip_daytrade_top10.csv')
    atomic_write_csv(dt_frame, paths.archive / f"cip_daytrade_top10_{result.stamp}.csv")
    blocks = daytrade.blocks_frame(daytrades)
    atomic_write_csv(blocks, paths.reports / 'cip_daytrade_levels_24h.csv')
    atomic_write_csv(blocks, paths.archive / f"cip_daytrade_levels_24h_{result.stamp}.csv")

    # Gainers: 24h from the whole screened universe, 1h and 4h from the analyzed coins' hourly bars
    session = market['Session']
    analyzed = result.results.rename(columns={'Close': 'Price'}).assign(Session=session)
    lists = {'1h': gainers(analyzed, 'Change_1h', settings.gainers_top, settings.gainers_min_change / 4),
             '4h': gainers(analyzed, 'Change_4h', settings.gainers_top, settings.gainers_min_change / 2),
             '24h': universe_gainers(universe, settings.gainers_top, settings.gainers_min_change)}
    for window, frame in lists.items():
        atomic_write_csv(frame, paths.reports / f"cip_gainers_{window}.csv")
        atomic_write_text(paths.reports / f"cip_gainers_{window}.inc.html",
                          render_gainers(frame, window, result.generated))
        log.info("gainers %s: %d coins", window, len(frame))

    now_how = oca_market.sessions.hour_of_week(now)
    atomic_write_csv(profile.round(4), paths.reports / 'cip_peak_hours.csv')
    atomic_write_text(paths.reports / 'cip_peak_hours.inc.html',
                      render_peak_hours(profile, market['Market_Windows'], now_how, result.generated, len(profiles)))
    public_market = {k: v for k, v in market.items() if k != 'Market_Windows'}
    public_market.update({'Generated': result.generated, 'Trading_Day': day.isoformat(), 'Weekend': weekend,
                          'Flatten_Time': settings.flatten_time})
    atomic_write_text(paths.reports / 'cip_market.json', json.dumps(clean_for_json(public_market), indent=2,
                                                                    default=str))

    csv_results = results.drop(columns=[c for c in DROP_FROM_CSV if c in results.columns])
    atomic_write_csv(csv_results, paths.reports / 'cip_candidates.csv')
    atomic_write_csv(csv_results, paths.archive / f"cip_candidates_{result.stamp}.csv")
    if not universe.empty:
        atomic_write_csv(universe, paths.archive / f"cip_universe_{result.stamp}.csv")

    feed = {'coinbase': 'Coinbase', 'coingecko': 'a public data aggregator'}.get(source, 'a market-data provider')
    note = (f"{len(universe)} coins screened from {feed}, {len(rows)} analyzed" if not universe.empty
            else f"{len(rows)} requested coins analyzed")
    args = (result.results, result.generated, note, daytrades, day, label, weekend, settings.flatten_time, market,
            profile, now_how, now)
    fragment_html = render_report(*args)
    atomic_write_text(paths.reports / f"{REPORT}.inc.html", fragment_html)
    result.report_html = atomic_write_text(paths.reports / f"{REPORT}.html",
                                           standalone_page(TITLE, fragment_html, f"../css/{CSS_FILE}", DESCRIPTION))
    atomic_write_text(paths.archive / f"{REPORT}_{result.stamp}.html",
                      standalone_page(f"{TITLE} {result.generated[:16]}", fragment_html, f"../../css/{CSS_FILE}",
                                      DESCRIPTION))
    from . import public
    if public.enabled():          # the open website's copies: OCA's own analysis only (public.py)
        try:
            log.info("public copies: %s", ' '.join(public.write_all(paths.reports, now, result.generated)))
        except Exception as error:      # noqa: BLE001 - the run is written; the public copies wait for the next run
            log.warning("public copies not written: %s", error)
    result.daytrade_watchlist = write_daytrade_watchlist(paths, daytrades, day, result.stamp)
    prune_runs(paths.archive, settings.keep_runs)
    prune_runs(paths.watchlists / 'archive', settings.keep_runs)
    log.info("run %s finished: %d analyzed, %d failed%s", result.stamp, len(rows), len(result.failed),
             f" ({', '.join(result.failed)})" if result.failed else '')
    return result


# ---------------------------------------------------------------- validation and confidence (phase 4)
#
# Files under ~/oca_data/screeners/cip/validation:
#   cip_validation_<day>.csv / _blocks_<day>.csv      each pick's replayed result / each block trade
#   cip_validation_<day>.inc.html                     that day's validation page
#   cip_validation_latest.inc.html / .html            the newest validated day (the website page)
#   cip_confidence.json / .inc.html / .html           the confidence model
#   learning.jsonl / learning_blocks.jsonl            the learning databases (one line per pick / block trade)


def run_validation(paths: Paths, provider, day: datetime.date, now, notional: float = 1000.0,
                   cutoff: str = '00:30', flatten: str = '23:55'):
    """Validates one trading day and writes its CSV files and pages. Returns the ValidationResult."""
    from . import validate
    from .report_validation import VALIDATION_DESCRIPTION, VALIDATION_TITLE, render_validation
    now = pd.Timestamp(now)
    now = now.tz_localize(MARKET_TZ) if now.tzinfo is None else now.tz_convert(MARKET_TZ)
    paths.create()
    atomic_write_text(paths.css / CSS_FILE, stylesheet_text())
    result = validate.validate_day(paths, provider, day, now, notional, cutoff, flatten)
    if result.list_time is None:
        return result
    total = validate.summary(result.rows)
    block_totals = validate.block_summary(result.blocks)
    folder = paths.validation
    atomic_write_csv(pd.DataFrame(result.rows, columns=validate.RESULT_COLUMNS), folder / f"cip_validation_{day}.csv")
    atomic_write_csv(pd.DataFrame(result.blocks, columns=validate.BLOCK_RESULT_COLUMNS),
                     folder / f"cip_validation_blocks_{day}.csv")
    html = render_validation(day, result.rows, total, result.blocks, block_totals, notional, result.list_time,
                             now.strftime(TIMESTAMP_FORMAT), result.missing)
    atomic_write_text(folder / f"cip_validation_{day}.inc.html", html)
    latest = folder / 'cip_validation_latest.inc.html'
    newest = max([p.name[15:25] for p in folder.glob('cip_validation_????-??-??.inc.html')], default='')
    from . import public
    if public.enabled():          # the open website's copies: % and counts only (report_validation.PUBLIC_DROP)
        pub = render_validation(day, result.rows, total, result.blocks, block_totals, notional, result.list_time,
                                now.strftime(TIMESTAMP_FORMAT), result.missing, public=True)
        atomic_write_text(folder / f"cip_validation_{day}_public.inc.html", pub)
        if str(day) >= newest:
            atomic_write_text(folder / 'cip_validation_latest_public.inc.html', pub)
    if str(day) >= newest:        # validating an older day again never replaces the latest page
        atomic_write_text(latest, html)
        atomic_write_text(folder / 'cip_validation_latest.html',
                          standalone_page(f"{VALIDATION_TITLE} {day}", html, f"../css/{CSS_FILE}",
                                          VALIDATION_DESCRIPTION))
    log.info("validation %s: %d of %d traded, %d wins, net %.2f; %d block trades",
             day, total['taken'], total['picks'], total['wins'], total['net_dollars'], len(result.blocks))
    return result


def run_confidence(paths: Paths, now, lookback_days: int = 60) -> dict:
    """Rebuilds the confidence model from the learning databases and writes its files."""
    from . import confidence
    from .report_validation import CONFIDENCE_DESCRIPTION, CONFIDENCE_TITLE, render_confidence
    now = pd.Timestamp(now)
    now = now.tz_localize(MARKET_TZ) if now.tzinfo is None else now.tz_convert(MARKET_TZ)
    paths.create()
    atomic_write_text(paths.css / CSS_FILE, stylesheet_text())
    model = confidence.build(paths.validation, lookback_days)
    generated = now.strftime(TIMESTAMP_FORMAT)
    folder = paths.validation
    atomic_write_text(folder / 'cip_confidence.json', json.dumps(clean_for_json({**model, 'generated': generated}),
                                                                 indent=2, default=str))
    html = render_confidence(model, generated)
    atomic_write_text(folder / 'cip_confidence.inc.html', html)
    atomic_write_text(folder / 'cip_confidence.html',
                      standalone_page(CONFIDENCE_TITLE, html, f"../css/{CSS_FILE}", CONFIDENCE_DESCRIPTION))
    log.info("confidence %s (%.0f) from %d trades over %d days", model['confidence']['label'],
             model['confidence']['score'], model['overall']['taken'], model['days'])
    return model
