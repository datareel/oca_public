# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The learning database feed (the trader record) from a day's ledger: TradeDay > TradeBook (one per api / mode / core)
> Trade (oca_trader.report.day_trades) > Fill (every filled order of that coin) and a Lesson in plain words.

  learn:<day>                                       TradeDay
  learn:<day>:<api>:<mode>:<core>                   TradeBook
  learn:<day>:<api>:<mode>:<core>:trade:<product>:<n>   Trade
  ...:fill:<client_order_id>                        Fill
  ...:lesson                                        Lesson
"""

import datetime
from pathlib import Path

from .. import jsonl, spec


def _tags(t):
    tags = []
    res = (t.get('Result') or '').lower()
    if res:
        tags.append(res)
    exits = t.get('Exits') or ''
    for key, tag in (('stop', 'stopped'), ('T1', 'target_1'), ('T2', 'target_2'), ('flatten', 'flattened')):
        if key.lower() in exits.lower():
            tags.append(tag)
    if t.get('Exit_Mode'):
        tags.append('exit_' + str(t['Exit_Mode']).lower())
    return tags


def day_objects(ledger_path, api='coinbase', mode='virtual', core='public', node=None):
    from oca_trader.ledger import Ledger
    from oca_trader.report import day_trades
    path = Path(ledger_path)
    day = datetime.date.fromisoformat(path.stem)
    ledger = Ledger(path)
    trades, total = day_trades(day, ledger, None)
    recs = ledger.records
    start = next((r for r in recs if r['event'] == 'start_of_day'), {})
    flattened = any(r['event'] == 'flattened' for r in recs)
    root = 'learn:%s' % day
    book = '%s:%s:%s:%s' % (root, api, mode, core or 'public')
    when = datetime.datetime.combine(day, datetime.time(0, 0))
    from oca_common import clock
    when = when.replace(tzinfo=clock.ET).astimezone(datetime.timezone.utc)
    out = [jsonl.make('TradeDay', root, time=when, node=node, src=path.name, day=str(day),
                      weekend=clock.is_weekend(day), narrative='The trader record of %s.' % day)]
    wins = sum(1 for t in trades if t.get('Result') == 'Win')
    out.append(jsonl.make(
        'TradeBook', book, root, time=when, node=node, src=path.name, api=api, mode=mode, core=core or 'public',
        start_cash=start.get('cash'), trades=len(trades), wins=wins, net=total.get('Net'), fees=total.get('Fees'),
        flattened=flattened,
        narrative='%s %s (%s): %d trades, %d wins, net %s after %s fees%s.' % (
            api, mode, core or 'public', len(trades), wins, total.get('Net'), total.get('Fees'),
            '; flattened at the end of the day' if flattened else '')))
    filled = {}
    for r in recs:
        if r['event'] == 'placed':
            filled.setdefault(r['intent']['client_order_id'], {'intent': r['intent']})
        elif r['event'] == 'status' and r.get('status') == 'FILLED':
            filled.setdefault(r['client_order_id'], {})['fill'] = r
    seq = {}
    for t in trades:
        pid = t['Product']
        seq[pid] = seq.get(pid, 0) + 1
        tid = '%s:trade:%s:%d' % (book, pid, seq[pid])
        m = {spec.member_name(c): t.get(c) for c in spec.TRADE_COLUMNS}
        out.append(jsonl.make('Trade', tid, book, time=when, node=node, src=path.name, n=seq[pid], **m,
                              narrative='%s: entered %s, exits %s; %s, net %s (%s) after %s fees.' % (
                                  pid, t.get('Entry') or '-', t.get('Exits') or '-', t.get('Result'), t.get('Net'),
                                  t.get('Net_Pct'), t.get('Fees'))))
        for cid, f in filled.items():
            intent, fill = f.get('intent') or {}, f.get('fill')
            if fill is None or intent.get('product') != pid:
                continue
            out.append(jsonl.make(
                'Fill', '%s:fill:%s' % (tid, cid), tid, time=when, node=node, src=path.name, client_order_id=cid,
                product_id=pid, leg=intent.get('leg'), side=intent.get('side'), order_type=intent.get('order_type'),
                purpose=intent.get('purpose'), filled_qty=fill.get('filled_qty'), filled_price=fill.get('filled_price'),
                fee=fill.get('fee'), fill_time=fill.get('time'),
                narrative='%s %s %s (%s) at %s.' % (intent.get('side'), fill.get('filled_qty'), pid, intent.get('leg'),
                                                   fill.get('filled_price'))))
        out.append(jsonl.make('Lesson', '%s:lesson' % tid, tid, time=when, node=node, src=path.name, product_id=pid,
                              result=t.get('Result'), net=t.get('Net'), tags=_tags(t),
                              narrative='%s was a %s: %s.' % (pid, (t.get('Result') or 'trade').lower(),
                                                             t.get('Exits') or 'no exits recorded')))
    return day, out


def feed_day(ledger_path, api='coinbase', mode='virtual', core='public', env=None):
    day, objs = day_objects(ledger_path, api, mode, core)
    return jsonl.append('learn', day, objs, env)


def futures_day_objects(ledger_path, api='coinbase', core='public', node=None):
    """The shorts ledger (trading/coinbase/virtual_futures/<day>.jsonl, oca_trader/shorts.py) in the same classes:
    TradeBook mode virtual_futures; one Trade per short (entry_filled .. closed), its two Fills and a Lesson."""
    import json as _json
    from oca_common import clock
    path = Path(ledger_path)
    day = datetime.date.fromisoformat(path.stem)
    recs = [_json.loads(x) for x in path.read_text().splitlines() if x.strip()] if path.exists() else []
    root = 'learn:%s' % day
    book = '%s:%s:%s:%s' % (root, api, 'virtual_futures', core or 'public')
    when = datetime.datetime.combine(day, datetime.time(0, 0)).replace(tzinfo=clock.ET).astimezone(clock.UTC)
    start = next((r for r in recs if r['event'] == 'start_of_day'), {})
    opens = {}
    trades = []
    for r in recs:
        if r['event'] == 'entry_filled':
            opens[r['product']] = r
        elif r['event'] == 'closed' and r['product'] in opens:
            e = opens.pop(r['product'])
            net = round((r.get('pnl') or 0) - (r.get('fee') or 0) - (e.get('fee') or 0), 2)
            notional = (e.get('price') or 0) * (e.get('contracts') or 0)
            trades.append((e, r, net, notional))
    wins = sum(1 for _, _, n, _ in trades if n > 0)
    out = [jsonl.make('TradeDay', root, time=when, node=node, src=path.name, day=str(day),
                      weekend=clock.is_weekend(day), narrative='The trader record of %s.' % day),
           jsonl.make('TradeBook', book, root, time=when, node=node, src=path.name, api=api, mode='virtual_futures',
                      core=core or 'public', start_cash=start.get('cash'), trades=len(trades), wins=wins,
                      net=round(sum(n for _, _, n, _ in trades), 2),
                      fees=round(sum((r.get('fee') or 0) + (e.get('fee') or 0) for e, r, _, _ in trades), 6),
                      flattened=any(r['event'] == 'flattened' for r in recs),
                      narrative='Futures shorts: %d trades, %d wins.' % (len(trades), wins))]
    seq = {}
    for e, r, net, notional in trades:
        p = e['product']
        seq[p] = seq.get(p, 0) + 1
        tid = '%s:trade:%s:%d' % (book, p, seq[p])
        result = 'Win' if net > 0 else 'Loss' if net < 0 else 'Breakeven'
        out.append(jsonl.make('Trade', tid, book, time=when, node=node, src=path.name, n=seq[p], day=str(day),
                              product_id=p, entry='short %s x %s' % (e.get('contracts'), e.get('price')),
                              exit_mode=r.get('how'), result=result, net=net,
                              net_pct=(net / notional) if notional else None, fees=(r.get('fee') or 0) + (e.get('fee') or 0),
                              cost=notional, avg_buy=r.get('price'), avg_sell=e.get('price'), exits=r.get('how'),
                              narrative='%s short: sold %s contracts at %s, bought back at %s (%s), net %s.' % (
                                  p, e.get('contracts'), e.get('price'), r.get('price'), r.get('how'), net)))
        for leg, x, side in (('short', e, 'SELL'), ('cover', r, 'BUY')):
            out.append(jsonl.make('Fill', '%s:fill:%s' % (tid, leg), tid, time=when, node=node, src=path.name,
                                  client_order_id=x.get('client_order_id') or leg, product_id=p, leg=leg, side=side,
                                  order_type='SELL_STOP' if leg == 'short' else (r.get('how') or ''),
                                  purpose='entry' if leg == 'short' else 'exit',
                                  filled_qty=e.get('contracts'), filled_price=x.get('price'), fee=x.get('fee'),
                                  fill_time=x.get('time'), narrative='%s %s at %s.' % (side, p, x.get('price'))))
        out.append(jsonl.make('Lesson', '%s:lesson' % tid, tid, time=when, node=node, src=path.name, product_id=p,
                              result=result, net=net, tags=[result.lower(), 'short', 'exit_%s' % r.get('how')],
                              narrative='%s short was a %s: %s.' % (p, result.lower(), r.get('how'))))
    return day, out


def feed_futures_day(ledger_path, api='coinbase', core='public', env=None):
    day, objs = futures_day_objects(ledger_path, api, core)
    return jsonl.append('learn', day, objs, env)

