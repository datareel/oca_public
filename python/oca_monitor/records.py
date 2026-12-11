# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The records behind the OCA journal, picks and news learning windows, read from the files OCA already writes (the
twin of oca_prod cpp/ocamon/records_model.h; both windows' --dump text is equal):

  journal   <root>/var/oca_db/learn/<day>.jsonl (TradeBook > Trade > Fill / Lesson: the trader's record) and
            var/oca_db/journal/<day>.jsonl (JournalDay > Refusal / Missed / Scorecard / LossReview)
  picks     <root>/screeners/cip/reports/cip_daytrade_top10.csv and cip_candidates.csv (the CIP list), today's ledger
            of the trader's mode (what the trader did with each pick) and var/oca_news/<day>.jsonl (the coin's news)
  learning  <root>/var/oca_news/learn/<day>.jsonl (each coin that moved 15% or more in a day: runner or dump, the news
            items before the move, their tones, tags and titles), and var/oca_news/<day>.jsonl (the news by source)

Read only. Days are ET days; a missing day file is skipped.
"""

from __future__ import annotations

import datetime
import os
import re

from .common import dump, fnum, isnan, jstr, money, num, parse_line, read_csv, read_json, read_text


def cell(v) -> str:
    """A JSON value as table text: strings as they are, floats %.10g, lists joined with ', ', objects as JSON."""
    if v is None:
        return ''
    if isinstance(v, bool):
        return 'true' if v else 'false'
    if isinstance(v, str):
        return v
    if isinstance(v, float):
        return '%.10g' % v
    if isinstance(v, int):
        return str(v)
    if isinstance(v, list):
        return ', '.join(cell(x) for x in v)
    return dump(v)


def field(j, k) -> str:
    return cell(j.get(k)) if isinstance(j, dict) else ''


def pct(fraction) -> str:
    return '%.2f%%' % (100 * fraction)


def lines_of(path):
    out = []
    for line in read_text(path).split('\n'):
        try:
            j = parse_line(line)
        except ValueError:
            continue
        if isinstance(j, dict):
            out.append(j)
    return out


def day_list(last_day: str, days: int):
    """The ET days from last_day back, oldest first."""
    d = datetime.date(int(last_day[0:4]), int(last_day[5:7]), int(last_day[8:10]))
    return [(d - datetime.timedelta(days=i)).strftime('%Y-%m-%d') for i in range(max(1, days) - 1, -1, -1)]


# ---- journal ----

class Journal:
    def __init__(self):
        self.days, self.trades, self.fills, self.refusals, self.missed, self.losses = [], [], [], [], [], []
        self.n = self.wins = 0
        self.net = self.fees = 0.0


def journal(root, mode, last_day, days=7):
    j = Journal()
    for day in day_list(last_day, days):
        learn = lines_of(root + '/var/oca_db/learn/' + day + '.jsonl')
        jr = lines_of(root + '/var/oca_db/journal/' + day + '.jsonl')
        if not learn and not jr:
            continue
        books = {r['event_id'] for r in learn if r.get('class') == 'TradeBook' and r.get('mode') == mode}
        trades = [r for r in learn if r.get('class') == 'Trade' and r.get('parent') in books]
        tids = {r['event_id'] for r in trades}
        lessons = {r.get('parent'): r for r in learn if r.get('class') == 'Lesson' and r.get('parent') in tids}
        roots = {r['event_id'] for r in jr if r.get('class') == 'JournalDay' and r.get('mode') == mode}
        score = next((r for r in jr if r.get('class') == 'Scorecard' and r.get('parent') in roots), None)
        day_net = day_fees = 0.0
        day_wins = 0
        for t in trades:
            net = num(t, 'net')
            day_net += net
            day_fees += num(t, 'fees')
            day_wins += field(t, 'result') == 'Win'
            j.trades.append([day, field(t, 'product_id'), field(t, 'entry'), field(t, 'exit_mode'), field(t, 'result'),
                             money(net, True), pct(num(t, 'net_pct')), money(num(t, 'fees')), money(num(t, 'cost')),
                             field(t, 'avg_buy'), field(t, 'avg_sell'), field(t, 'exits'),
                             field(lessons.get(t['event_id'], {}), 'tags')])
        for r in learn:
            if r.get('class') == 'Fill' and r.get('parent') in tids:
                j.fills.append([day, field(r, 'fill_time'), field(r, 'product_id'), field(r, 'side'), field(r, 'leg'),
                                field(r, 'purpose'), field(r, 'filled_qty'), field(r, 'filled_price'), field(r, 'fee')])
        refs = [r for r in jr if r.get('class') == 'Refusal' and r.get('parent') in roots]
        refs.sort(key=lambda r: (-num(r, 'count'), field(r, 'reason'), field(r, 'product_id')))
        for r in refs:
            j.refusals.append([day, field(r, 'product_id'), '%d' % int(num(r, 'count')), field(r, 'first_time'),
                               field(r, 'reason')])
        for r in jr:
            if r.get('class') == 'Missed' and r.get('parent') in roots:
                np_ = r.get('net_pct')
                j.missed.append([day, field(r, 'product_id'), field(r, 'outcome'),
                                 pct(np_) if isinstance(np_, (int, float)) and not isinstance(np_, bool) else '',
                                 field(r, 'why_not')])
            elif r.get('class') == 'LossReview' and r.get('parent') in roots:
                j.losses.append([day, field(r, 'product_id'), field(r, 'side'), field(r, 'entry_style'),
                                 field(r, 'entry_time') + '-' + field(r, 'exit_time'), money(num(r, 'net'), True),
                                 pct(num(r, 'net_pct')), field(r, 'regime'), field(r, 'causes')])
        j.days.append([day, str(len(trades)), str(day_wins), money(day_net, True), money(day_fees),
                       field(score, 'refused') if score else '', field(score, 'missed_wins') if score else '',
                       (field(score, 'picks') + ' / ' + field(score, 'picks_won')) if score else ''])
        j.n += len(trades)
        j.wins += day_wins
        j.net += day_net
        j.fees += day_fees
    return j


JOURNAL_TABLES = [
    ('Days', [('Day', 95), ('Trades', 60), ('Wins', 50), ('Net', 100), ('Fees', 90), ('Refused', 70), ('Missed wins', 90),
              ('Picks / won', 90)], 'days'),
    ('Trades', [('Day', 95), ('Coin', 110), ('Entry', 90), ('Exit mode', 90), ('Result', 60), ('Net', 90), ('Net %', 70),
                ('Fees', 80), ('Cost', 100), ('Avg buy', 100), ('Avg sell', 100), ('Exits', 160), ('Lesson', 240)], 'trades'),
    ('Fills', [('Day', 95), ('Time', 150), ('Coin', 110), ('Side', 60), ('Leg', 60), ('Purpose', 80), ('Qty', 110),
               ('Price', 100), ('Fee', 80)], 'fills'),
    ('Refusals', [('Day', 95), ('Coin', 110), ('Times', 60), ('First', 150), ('Reason', 600)], 'refusals'),
    ('Missed wins', [('Day', 95), ('Coin', 110), ('Outcome', 90), ('Net %', 70), ('Why not traded', 600)], 'missed'),
    ('Loss reviews', [('Day', 95), ('Coin', 110), ('Side', 60), ('Entry', 90), ('Held', 140), ('Net', 90), ('Net %', 70),
                      ('Regime', 70), ('Likely causes', 700)], 'losses'),
]


def journal_head(root, mode, days, j):
    return 'OCA journal %s %s %s..%s: %d trades (%d won), net %s, fees %s; %d refusals, %d missed wins, %d loss reviews' % (
        root, mode, days[0], days[-1], j.n, j.wins, money(j.net, True), money(j.fees), len(j.refusals), len(j.missed),
        len(j.losses))


# ---- picks ----

class Picks:
    def __init__(self):
        self.picks, self.news = [], []
        self.list_day = ''
        self.candidates = 0


def _verdicts(root, mode, day):
    """What the trader did with each coin today: held, placed (with its entry), else its last refusal."""
    out = {}
    for e in lines_of(root + '/trading/coinbase/' + mode + '/' + day + '.jsonl'):
        ev = jstr(e, 'event')
        if ev in ('placed', 'previewed'):
            it = e['intent'] if isinstance(e.get('intent'), dict) else e
            if jstr(it, 'side') == 'BUY':
                out[jstr(it, 'product')] = 'placed'
        elif ev == 'refused':
            p = jstr(e, 'product')
            if out.get(p, '') != 'placed':
                out[p] = 'refused: ' + jstr(e, 'reason')
    acct = read_json(root + '/trading/coinbase/' + mode + '/account.json')
    pos = acct.get('positions') if isinstance(acct, dict) else None
    if isinstance(pos, dict):
        for k in sorted(pos):
            v = pos[k]
            q = float(v) if isinstance(v, (int, float)) and not isinstance(v, bool) else num(v, 'qty')
            if q > 0:
                out[k] = 'held'
    return out


def picks(root, mode, day):
    p = Picks()
    rows = read_csv(root + '/screeners/cip/reports/cip_daytrade_top10.csv')
    p.candidates = len(read_csv(root + '/screeners/cip/reports/cip_candidates.csv'))
    verdict = _verdicts(root, mode, day)
    news = [n for n in lines_of(root + '/var/oca_news/' + day + '.jsonl')]
    news.reverse()
    coins = []
    for r in rows:
        g = r.get
        c = g('Product', '')
        coins.append(c)
        mine = [n for n in news if isinstance(n.get('products'), list) and c in n['products']]
        tones = {}
        for n in mine:
            t = field(n, 'tone') or '-'
            tones[t] = tones.get(t, 0) + 1
        if not p.list_day:
            p.list_day = g('Trading_Day', '')
        p.picks.append([g('DT_Rank', ''), c, g('Day_Trade_Score', ''), g('Entry_Style', ''), g('Buy_Start', ''),
                        g('Stop_Exit', ''), g('Sell_Target_1', ''), g('Reward_Risk', ''), g('Peak_State', ''),
                        g('Warnings', ''), verdict.get(c, '-'),
                        '%d (%s)' % (len(mine), ', '.join('%s %d' % (k, tones[k]) for k in sorted(tones))) if mine else '0'])
    for n in news:
        prods = n.get('products') if isinstance(n.get('products'), list) else []
        for c in coins:
            if c in prods:
                p.news.append([c, field(n, 'time'), field(n, 'source'), field(n, 'tone'), field(n, 'weight'),
                               field(n, 'title')])
    return p


PICKS_TABLES = [
    ('Picks', [('Rank', 50), ('Coin', 110), ('Score', 60), ('Entry style', 90), ('Buy start', 100), ('Stop', 100),
               ('Target 1', 100), ('R:R', 60), ('Peak', 90), ('Warnings', 260), ('Trader', 300), ('News', 160)], 'picks'),
    ('Headlines', [('Coin', 110), ('Time', 170), ('Source', 120), ('Tone', 70), ('Weight', 60), ('Title', 800)], 'news'),
]


def picks_head(root, mode, day, p):
    return 'OCA picks %s %s %s: list of %s, %d picks of %d candidates, %d headlines on the picks' % (
        root, mode, day, p.list_day or '-', len(p.picks), p.candidates, len(p.news))


# ---- news learning ----

STOP_WORDS = set('''about above after again against amid among from have into more most over than that their them then
there these they this those through under until very what when where which while with would will your just also been
being both each here like only other same some such were said says could should price prices crypto token tokens coin
coins market markets today week news'''.split())

WORD_RE = re.compile(r'[a-z][a-z0-9]{3,}')


class Learning:
    def __init__(self):
        self.days, self.cases, self.catalysts, self.phrases, self.sources = [], [], [], [], []
        self.n = self.runners = self.dumps = self.caught = 0


def _miss(c) -> str:
    """Why the news stack did not see a move coming ('' when it did)."""
    tones = c.get('tones') if isinstance(c.get('tones'), list) else []
    if num(c, 'items_before') <= 0:
        return 'no news before'
    want = 'bullish' if field(c, 'direction') == 'runner' else 'bearish'
    if want in tones:
        return ''
    return 'news, wrong tone' if tones else 'news, no tone'


def learning(root, last_day, days=7):
    L = Learning()
    cat = {}            # (by, which) -> [cases, runners, dumps, move sum]
    words = {}
    src = {}            # source -> [items, on movers]
    for day in day_list(last_day, days):
        cases = lines_of(root + '/var/oca_news/learn/' + day + '.jsonl')
        items = lines_of(root + '/var/oca_news/' + day + '.jsonl')
        movers = {field(c, 'product_id') for c in cases}
        for n in items:
            s = field(n, 'source') or '-'
            prods = n.get('products') if isinstance(n.get('products'), list) else []
            v = src.setdefault(s, [0, 0])
            v[0] += 1
            v[1] += any(p in movers for p in prods)
        if not cases and not items:
            continue
        cases.sort(key=lambda c: (-abs(num(c, 'move_pct')), field(c, 'product_id')))
        r = sum(1 for c in cases if field(c, 'direction') == 'runner')
        caught = sum(1 for c in cases if not _miss(c))
        L.days.append([day, str(len(cases)), str(r), str(len(cases) - r), str(caught), str(len(items))])
        L.n += len(cases)
        L.runners += r
        L.dumps += len(cases) - r
        L.caught += caught
        for c in cases:
            why = _miss(c)
            mv = num(c, 'move_pct')
            L.cases.append([day, field(c, 'product_id'), field(c, 'direction'), '%.2f%%' % mv, field(c, 'items_before'),
                            field(c, 'tones'), field(c, 'tags'), field(c, 'first_item_time'), 'yes' if not why else 'no', why])
            runner = field(c, 'direction') == 'runner'
            keys = [('tag', t) for t in (c.get('tags') or []) if isinstance(t, str)]
            keys += [('tone', t) for t in (c.get('tones') or []) if isinstance(t, str)]
            keys.append(('news before', 'yes' if num(c, 'items_before') > 0 else 'no'))
            for k in sorted(set(keys)):
                v = cat.setdefault(k, [0, 0, 0, 0.0])
                v[0] += 1
                v[1 if runner else 2] += 1
                v[3] += mv
            seen = set()
            for t in c.get('titles') or []:
                if isinstance(t, str):
                    seen.update(w for w in WORD_RE.findall(t.lower()) if w not in STOP_WORDS)
            for w in seen:
                v = words.setdefault(w, [0, 0, 0, 0.0])
                v[0] += 1
                v[1 if runner else 2] += 1
                v[3] += mv
    for (by, which) in sorted(cat):
        v = cat[(by, which)]
        L.catalysts.append([by, which, str(v[0]), str(v[1]), str(v[2]), '%.2f%%' % (v[3] / v[0])])
    for w in sorted(words, key=lambda w: (-words[w][0], w))[:40]:
        v = words[w]
        L.phrases.append([w, str(v[0]), str(v[1]), str(v[2]), '%.2f%%' % (v[3] / v[0])])
    for s in sorted(src, key=lambda s: (-src[s][0], s)):
        v = src[s]
        L.sources.append([s, str(v[0]), str(v[1]), '%.1f%%' % (100.0 * v[1] / v[0] if v[0] else 0.0)])
    return L


LEARN_TABLES = [
    ('Days', [('Day', 95), ('Moves', 60), ('Runners', 70), ('Dumps', 60), ('Caught', 60), ('News items', 80)], 'days'),
    ('Moves', [('Day', 95), ('Coin', 120), ('Direction', 70), ('Move', 70), ('Items before', 90), ('Tones', 140),
               ('Tags', 200), ('First item', 170), ('Caught', 60), ('Why missed', 160)], 'cases'),
    ('Catalysts', [('By', 90), ('Which', 160), ('Moves', 60), ('Runners', 70), ('Dumps', 60), ('Mean move', 80)], 'catalysts'),
    ('Phrases', [('Word', 160), ('Moves', 60), ('Runners', 70), ('Dumps', 60), ('Mean move', 80)], 'phrases'),
    ('Sources', [('Source', 160), ('Items', 70), ('On movers', 80), ('Rate', 70)], 'sources'),
]


def learning_head(root, days, L):
    return 'OCA news learning %s %s..%s: %d moves of 15%% or more (%d runners, %d dumps), %d caught by the news' % (
        root, days[0], days[-1], L.n, L.runners, L.dumps, L.caught)


def tables_text(head, spec, obj, most=60):
    from .common import table_text
    out = [head]
    for name, cols, attr in spec:
        out += table_text(name, cols, getattr(obj, attr), most)
    return '\n'.join(out) + '\n'
