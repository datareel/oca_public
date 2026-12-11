# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
One TAM or FAM run.

  1. the model's candidate coins (from the Coinbase snapshot; FAM adds CoinGecko fundamentals)
  2. every candidate analyzed on daily bars: score 0-100, rating, reasons
  3. the top 10: the best scores the model allows as a plan (not cooling down after a stop or sell signal)
  4. the plan book: every active plan is followed on the hourly bars since the last run, gets the model's
     warnings and its time limits; a top 10 coin with no active plan gets a new one; a plan still waiting for
     its entry is cancelled when its coin leaves the top 10 (one that is bought stays until it closes)
  5. the same for every watch list of every profile, each with its own plan book; a watch list coin gets a
     plan when the model rates it a buy, and its sell warnings either way
  6. the files

Files (<key> is tam or fam), under ~/oca_data/screeners/<key>:
  reports/<key>_top10.html / .inc.html     the page: the top 10 cards, plans still open, closed plans, all coins
  reports/<key>_top10.csv                  the top 10 with every level, date and warning
  reports/<key>_candidates.csv             every analyzed coin, best first
  reports/<key>_plans.json                 the plan book
  reports/<key>_summary.json               run time, counts, warnings and closed plan results (the site's
                                           update status page)
  reports/archive/<key>_<kind>_<stamp>.*   each run's page and CSV files
  css/oca_cip.css                          the stylesheet
and under ~/oca_data/profiles/<user>/reports/<key>:
  <list>.html / .inc.html / .csv / _plans.json   each watch list's page, levels and plan book
  watchlists.json                                the user's lists (name, coins, run time) for the site
"""

from __future__ import annotations

import json
import logging
from dataclasses import dataclass, field
from pathlib import Path

import pandas as pd

from oca_cip.config import FILE_STAMP_FORMAT, TIMESTAMP_FORMAT
from oca_cip.htmlkit import CSS_FILE, clean_for_json, standalone_page, stylesheet_text
from oca_cip.marketdata import DataError
from oca_cip.storage import atomic_write_csv, atomic_write_text, prune_runs
from . import plans as P
from . import profiles
from .data import HoldData, close_time, et, weekly_bars

log = logging.getLogger('oca_hold.run')


class HoldModel:
    """What a model (TAM, FAM) provides. See python/oca_tam and python/oca_fam."""
    key = ''                     # tam | fam
    product = ''                 # OCA TAM
    product_long = ''
    title = ''                   # page title
    description = ''
    history_days = 400           # daily bars per coin
    min_bars = 200
    top = 10
    keep_runs = 60
    plan_ratings = ('BUY',)      # ratings that get a plan
    weekly_stop = False          # FAM: the stop is a weekly close
    max_new_per_week = 0         # issue: no more than this many new plans in any 7 days (FAM 12/08: 12 bought on 11/20); 0 = off

    def context(self, data: HoldData, snapshot: pd.DataFrame) -> dict:
        return {}

    def universe(self, data: HoldData, snapshot: pd.DataFrame, ctx: dict) -> list[tuple[str, dict]]:
        raise NotImplementedError

    def analyze(self, product: str, daily: pd.DataFrame, price: float, snap: dict, ctx: dict, now) -> dict:
        raise NotImplementedError

    def levels(self, row: dict, now) -> dict:
        raise NotImplementedError

    def warnings(self, row: dict, plan: dict | None, ctx: dict, now) -> list[dict]:
        return []

    def market_html(self, ctx: dict) -> str:
        return ''

    def intro_html(self) -> str:
        return ''


@dataclass
class HoldResult:
    stamp: str
    generated: str
    rows: dict = field(default_factory=dict)          # product -> analyzed row
    failed: dict = field(default_factory=dict)        # product -> why it was not analyzed (too_new ones too)
    too_new: set = field(default_factory=set)         # listed too recently for the model: not a failure
    picks: list = field(default_factory=list)          # top 10 products
    book: dict = field(default_factory=dict)
    watchlists: list = field(default_factory=list)     # (WatchList, page path)
    page: Path | None = None

    def errors(self) -> dict:
        """The coins that failed (no data, an error), without the young listings."""
        return {k: v for k, v in self.failed.items() if k not in self.too_new}


class Runner:
    def __init__(self, model: HoldModel, root: Path, provider, now):
        self.model, self.root = model, root
        self.now = et(now)
        self.dir = root / 'screeners' / model.key
        self.reports = self.dir / 'reports'
        self.archive = self.reports / 'archive'
        for path in (self.archive, self.dir / 'css'):
            path.mkdir(parents=True, exist_ok=True)
        cache = root / 'proc' / 'crypto_market_data' / 'daily'
        cache.mkdir(parents=True, exist_ok=True)
        self.data = HoldData(provider, cache, self.now)
        self.result = HoldResult(stamp=self.now.strftime(FILE_STAMP_FORMAT),
                                 generated=self.now.strftime(TIMESTAMP_FORMAT))
        self.ctx: dict = {}
        self.snaps: dict = {}
        self._hourly: dict = {}

    # ---------------------------------------------------------- analysis
    def analyze(self, product: str) -> dict | None:
        rows, failed = self.result.rows, self.result.failed
        if product in rows:
            return rows[product]
        if product in failed:
            return None
        try:
            daily, price = self.data.daily(product, self.model.history_days)
            if len(daily) < self.model.min_bars:   # a young listing: skipped, but not a failed coin
                failed[product] = f"only {len(daily)} daily bars, need at least {self.model.min_bars}"
                self.result.too_new.add(product)
                log.info("%s: skipped - %s", product, failed[product])
                return None
            row = self.model.analyze(product, daily, price, self.snaps.get(product, {}), self.ctx, self.now)
            row['_daily'] = daily
            rows[product] = row
            log.info("%s: %s score %.0f, %s", product, self.model.product, row['Score'], row['Rating'])
            return row
        except DataError as error:
            failed[product] = str(error)
            log.warning("%s: skipped - %s", product, error)
        except Exception as error:   # one bad coin never stops the run
            failed[product] = f"{type(error).__name__}: {error}"
            log.exception("%s: failed", product)
        return None

    def hourly(self, product: str, since) -> pd.DataFrame | None:
        since = et(since)
        have = self._hourly.get(product)
        if have is not None and have[0] <= since:
            return have[1]
        try:
            bars = self.data.hourly_since(product, since)
        except DataError as error:
            log.warning("%s: no hourly bars to follow the plan (%s)", product, error)
            return None
        self._hourly[product] = (since, bars)
        return bars

    # ---------------------------------------------------------- plans
    def follow(self, plan: dict) -> None:
        """Brings one active plan up to now."""
        product = plan['product']
        row = self.analyze(product)
        price = row['Price'] if row else None
        bars = self.hourly(product, plan['checked'])
        if price is None and bars is not None and len(bars):
            price = float(bars['Close'].iloc[-1])
        if price is None:          # no data at all this run: the plan waits for the next one
            log.warning("%s: no price this run, the %s plan is left as it is", product, self.model.key.upper())
            return
        warnings = (self.model.warnings(row, plan, self.ctx, self.now) if row else []) + \
            delisted(plan, self.ctx, self.now)
        weekly = weekly_bars(row['_daily']) if row is not None and self.model.weekly_stop else None
        P.update(plan, bars, warnings, self.now, price, weekly, close_time)

    def issue(self, book: dict, row: dict) -> dict | None:
        product = row['Product']
        if P.cooling(book, product, self.now):
            return None
        if self.model.max_new_per_week > 0:
            since = P.iso(self.now - pd.Timedelta(days=7))
            n = sum(1 for p in book['active'].values() if str(p.get('issued') or '') >= since) + \
                sum(1 for p in book['closed'] if str(p.get('issued') or '') >= since)
            if n >= self.model.max_new_per_week:
                log.info("%s: no plan, %d new plans in the last 7 days (max_new_per_week)", product, n)
                return None
        levels = self.model.levels(row, self.now)
        if not levels:
            return None
        plan = P.new_plan(self.model.key, product, self.now, row['Price'], row, levels)
        P.apply_warnings(plan, self.model.warnings(row, plan, self.ctx, self.now), self.now, row['Price'])
        if plan['status'] not in P.ACTIVE:      # a SELL signal already: no plan (it shows in the log)
            log.info("%s: no plan, %s", product, plan['close_reason'])
            return None
        book['active'][product] = plan
        log.info("%s: new %s plan, entry %.6g-%.6g by %s", product, self.model.key.upper(), plan['entry_low'],
                 plan['entry_high'], plan['entry_by'][:16])
        return plan

    def eligible(self, row: dict | None) -> bool:
        return row is not None and row.get('Rating') in self.model.plan_ratings

    def run_book(self, book: dict, products: list[str], keep_waiting: bool) -> None:
        """Follows the book's plans and issues plans for `products` (in order). keep_waiting=False cancels a
        waiting plan whose coin is not in `products`."""
        for plan in list(book['active'].values()):
            self.follow(plan)
            if plan['status'] == 'WAITING' and not keep_waiting and plan['product'] not in products:
                P.close(plan, 'Cancelled: no longer in the top 10 before the entry', None, self.now, 'CANCELLED')
            elif plan['status'] == 'WAITING' and not self.eligible(self.result.rows.get(plan['product'])):
                P.close(plan, 'Cancelled: the model no longer rates it a buy', None, self.now, 'CANCELLED')
        P.retire(book, self.now)
        for product in products:
            row = self.result.rows.get(product)
            if product not in book['active'] and self.eligible(row):
                self.issue(book, row)

    # ---------------------------------------------------------- the run
    def prepare(self) -> list[tuple[str, dict]]:
        """The snapshot, the model's market context and its candidate coins."""
        m = self.model
        atomic_write_text(self.dir / 'css' / CSS_FILE, stylesheet_text())
        try:
            snapshot = self.data.snapshot()
        except Exception as error:
            log.error("no snapshot from any source: %s", error)
            snapshot = pd.DataFrame()
        if not snapshot.empty:
            self.snaps = {r['product_id']: r for r in snapshot.to_dict(orient='records')}
        self.ctx = m.context(self.data, snapshot)
        source = str(snapshot['source'].iloc[0]) if 'source' in snapshot.columns and len(snapshot) else ''
        if source == 'coinbase':            # the coins trading on Coinbase now (CoinGecko lists every exchange)
            self.ctx['listed'] = set(snapshot['product_id'])     # (disabled products are left out of it)
        candidates = m.universe(self.data, snapshot, self.ctx)
        for product, snap in candidates:
            self.snaps[product] = {**self.snaps.get(product, {}), **snap}
        return candidates

    def watchlists_only(self, only_user: str | None = None) -> HoldResult:
        self.prepare()
        self.run_watchlists(only_user)
        return self.result

    def run(self, extra: list[str] = (), with_watchlists: bool = True, only_user: str | None = None) -> HoldResult:
        m, res = self.model, self.result
        candidates = self.prepare()
        book_path = self.reports / f"{m.key}_plans.json"
        book = P.load_book(book_path)
        symbols = list(dict.fromkeys([p for p, _ in candidates] + list(extra) + list(book['active'])))
        log.info("%s run %s: %d candidates, %d active plans", m.product, res.stamp, len(candidates),
                 len(book['active']))
        for product in symbols:
            self.analyze(product)

        ranked = sorted((r for r in res.rows.values() if self.eligible(r) and not P.cooling(book, r['Product'], self.now)),
                        key=lambda r: (-r['Score'], r['Product']))
        res.picks = [r['Product'] for r in ranked[:m.top]]
        self.run_book(book, res.picks, keep_waiting=False)
        # a pick that got no plan (a sell signal already) gives its place to the next best
        res.picks = [p for p in res.picks if p in book['active']]
        for r in ranked[m.top:]:
            if len(res.picks) >= m.top:
                break
            if r['Product'] not in book['active']:
                self.issue(book, r)
            if r['Product'] in book['active']:
                res.picks.append(r['Product'])
        res.book = book
        P.save_book(book_path, book)

        self.write_top(book)
        if with_watchlists:
            self.run_watchlists(only_user)
        prune_runs(self.archive, m.keep_runs)
        log.info("%s run %s finished: %d analyzed, %d failed, %d too new, top %d: %s", m.product, res.stamp,
                 len(res.rows), len(res.errors()), len(res.too_new), len(res.picks), ' '.join(res.picks))
        return res

    def run_watchlists(self, only_user: str | None) -> None:
        from .report import render_watchlist
        m, res = self.model, self.result
        by_user: dict = {}
        for wl in profiles.watchlists(self.root, only_user):
            folder = profiles.report_dir(self.root, wl.user, m.key)
            book_path = folder / f"{wl.stem}_plans.json"
            book = P.load_book(book_path)
            for product in list(dict.fromkeys(wl.products + list(book['active']))):
                self.analyze(product)
            self.run_book(book, wl.products, keep_waiting=True)
            P.save_book(book_path, book)
            html = render_watchlist(m, wl, self.result.rows, book, res.failed, res.generated, self.ctx, self.now)
            atomic_write_text(folder / f"{wl.stem}.inc.html", html)
            page = atomic_write_text(folder / f"{wl.stem}.html",
                                     standalone_page(f"{wl.name} {m.title}", html, watchlist_rel_css(m.key),
                                                     m.description, m.product))
            atomic_write_csv(levels_frame([(self.result.rows.get(p), book['active'].get(p)) for p in wl.products],
                                          self.now), folder / f"{wl.stem}.csv")
            res.watchlists.append((wl, page))
            by_user.setdefault(wl.user, []).append({
                'stem': wl.stem, 'name': wl.name, 'coins': wl.products, 'generated': res.generated,
                'plans': len(book['active']),
                'buys': sum(1 for p in wl.products if self.eligible(self.result.rows.get(p)))})
            log.info("watch list %s/%s: %d coins, %d active plans", wl.user, wl.stem, len(wl.products),
                     len(book['active']))
        for user, lists in by_user.items():
            atomic_write_text(profiles.report_dir(self.root, user, m.key) / 'watchlists.json',
                              json.dumps({'user': user, 'model': m.key, 'generated': res.generated, 'lists': lists},
                                         indent=1))

    def write_top(self, book: dict) -> None:
        from .report import render_top
        m, res = self.model, self.result
        rows = res.rows
        picks = [(rows[p], book['active'].get(p)) for p in res.picks]
        still = [(rows.get(p), plan) for p, plan in book['active'].items() if p not in res.picks]
        html = render_top(m, picks, still, book['closed'], rows, res.failed, res.generated, self.ctx, self.now)
        atomic_write_text(self.reports / f"{m.key}_top10.inc.html", html)
        from . import public
        if public.enabled():   # the open website's copy: OCA's own analysis only, no vendor data (public.py)
            atomic_write_text(self.reports / f"{m.key}_top10_public.inc.html",
                              public.render_top(m, picks, still, book['closed'], res.generated, rows))
        res.page = atomic_write_text(self.reports / f"{m.key}_top10.html",
                                     standalone_page(m.title, html, f"../css/{CSS_FILE}", m.description, m.product))
        atomic_write_text(self.archive / f"{m.key}_top10_{res.stamp}.html",
                          standalone_page(f"{m.title} {res.generated[:16]}", html, f"../../css/{CSS_FILE}",
                                          m.description, m.product))
        top = levels_frame(picks + still, self.now)
        atomic_write_csv(top, self.reports / f"{m.key}_top10.csv")
        atomic_write_csv(top, self.archive / f"{m.key}_top10_{res.stamp}.csv")
        cand = candidates_frame(rows)
        atomic_write_csv(cand, self.reports / f"{m.key}_candidates.csv")
        atomic_write_csv(cand, self.archive / f"{m.key}_candidates_{res.stamp}.csv")
        active = list(book['active'].values())
        levels = [w.get('level') for p in active for w in (p.get('warnings') or {}).values()]
        results = [p['result_pct'] for p in book['closed'] if isinstance(p.get('result_pct'), (int, float))]
        summary = {'model': m.key, 'generated': res.generated, 'analyzed': len(rows), 'failed': len(res.errors()),
                   'too_new': len(res.too_new),
                   'top10': res.picks, 'active_plans': len(active),
                   'open_positions': sum(1 for p in active if p['status'] == 'OPEN'),
                   'waiting_plans': sum(1 for p in active if p['status'] == 'WAITING'),
                   'warnings': {lv: levels.count(lv) for lv in ('SELL', 'TRIM', 'WATCH')},
                   'closed_plans': len(book['closed']), 'closed_wins': sum(1 for r in results if r > 0),
                   'closed_avg_pct': sum(results) / len(results) if results else None}
        atomic_write_text(self.reports / f"{m.key}_summary.json", json.dumps(clean_for_json(summary), indent=1))


def volume_pool(snapshot: pd.DataFrame, top: int = 100, min_quote_volume: float = 0.0) -> pd.DataFrame:
    """Coinbase USD coins by 24h dollar volume, most traded first, with no stablecoins or wrapped / staked
    tokens (the trader's pool). Volume_Rank counts every such coin, before the volume floor."""
    if snapshot is None or snapshot.empty:
        return pd.DataFrame()
    from oca_trader.planner import STABLECOINS, WRAPPED
    df = snapshot.copy()
    df = df[df['quote'].astype(str).str.upper() == 'USD']
    base = df['symbol'].astype(str).str.upper()
    df = df[~base.isin(STABLECOINS | WRAPPED)]
    if 'status' in df.columns:
        df = df[df['status'].astype(str).str.lower().isin(['online', 'nan', ''])]
    df['quote_volume_24h'] = pd.to_numeric(df['quote_volume_24h'], errors='coerce')
    df = df.sort_values('quote_volume_24h', ascending=False).reset_index(drop=True)
    df['Volume_Rank'] = range(1, len(df) + 1)
    return df[(df['Volume_Rank'] <= top) & (df['quote_volume_24h'] >= min_quote_volume)].reset_index(drop=True)


DELIST_HOURS = 6     # a coin must be missing from Coinbase's product list this long before it is a SELL


def delisted(plan: dict, ctx: dict, now) -> list[dict]:
    """
    A SELL warning once a coin has been missing from the Coinbase product list (or not online) for DELIST_HOURS:
    one short or partial product list never sells anything. The first time it was missing is kept in the plan.
    """
    listed = ctx.get('listed')
    meta = plan.setdefault('meta', {})
    if not listed:
        return []
    if plan['product'] in listed:
        meta.pop('missing_since', None)
        return []
    since = meta.setdefault('missing_since', P.iso(now))
    if et(now) - et(since) < pd.Timedelta(hours=DELIST_HOURS):
        return []
    return [{'code': 'delisted', 'level': 'SELL', 'text': 'No longer trading on Coinbase (missing from its product '
             f'list since {P.fmt_time(since)})', 'time': now, 'price': None}]


def levels_frame(items: list[tuple[dict | None, dict | None]], now) -> pd.DataFrame:
    """One line per coin with its plan's levels, dates and warnings (the CSV files)."""
    out = []
    for row, plan in items:
        if row is None and plan is None:
            continue
        product = row['Product'] if row else plan['product']
        price = row.get('Price') if row else None
        rec = {'Product': product, 'Name': (row or {}).get('Name') or (plan or {}).get('name', ''),
               'Score': (row or {}).get('Score'), 'Rating': (row or {}).get('Rating'), 'Price': price}
        if plan:
            status, todo = P.action(plan, price)
            rec.update({'Status': status, 'Action': todo, 'Issued': plan['issued'], 'Entry_Low': plan['entry_low'],
                        'Entry_High': plan['entry_high'], 'Entry_By': plan['entry_by'],
                        'Entry_Weight': plan['entry_weight'], 'Entered': plan['entered'],
                        'Average_Cost': P.average_cost(plan), 'Held': plan['held'], 'Stop': plan['current_stop'],
                        'Stop_Rule': plan['stop_rule'], 'Time_Stop': plan['time_stop'], 'Max_Hold': plan['max_hold'],
                        'Result_Pct': P.result(plan, price) if plan['status'] in P.ACTIVE else plan['result_pct']})
            for i, add in enumerate(plan['adds'], start=1):
                rec[f'Add_{i}'] = add['price']
                rec[f'Add_{i}_Weight'] = add['weight']
                rec[f'Add_{i}_Filled'] = add['filled']
            for i, t in enumerate(plan['targets'], start=1):
                rec[f'Sell_{i}'] = t['price']
                rec[f'Sell_{i}_Part'] = t['part']
                rec[f'Sell_{i}_ETA'] = t['eta']
                rec[f'Sell_{i}_Hit'] = t['hit']
            rec['Warnings'] = ' | '.join(f"{w['level']} since {w['since'][:16]}: {w['text']}"
                                         for w in plan['warnings'].values())
        out.append(rec)
    return pd.DataFrame(out)


def candidates_frame(rows: dict) -> pd.DataFrame:
    frame = pd.DataFrame([{k: v for k, v in r.items() if not k.startswith('_')} for r in rows.values()])
    if frame.empty:
        return frame
    return frame.sort_values(['Score', 'Product'], ascending=[False, True]).reset_index(drop=True)


def run(model: HoldModel, root: Path, provider, now=None, extra: list[str] = (), with_watchlists: bool = True,
        only_user: str | None = None) -> HoldResult:
    now = pd.Timestamp.now(tz='America/New_York') if now is None else now
    return Runner(model, root, provider, now).run(extra, with_watchlists, only_user)


def watchlist_rel_css(model_key: str) -> str:
    """From profiles/<user>/reports/<key>/ to screeners/<key>/css (the stand-alone watch list pages)."""
    return f"../../../../screeners/{model_key}/css/{CSS_FILE}"

