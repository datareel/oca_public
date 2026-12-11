# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
The journal feed: what the trader refused, the picks it missed that won, and the day's scorecard.

  journal:<day>:<mode>:<core>                  JournalDay
  ...:refusal:<product>:<reason key>           Refusal   (each product + reason once, with its count and first time)
  ...:missed:<product>                         Missed    (a validated pick that won but was never entered)
  ...:scorecard                                Scorecard
  ...:loss:<product>:<n>                       LossReview (oca_trader/loss_review.py: one a losing trade; the full
                                               record stays in trading/coinbase/<mode>/losses/<day>.jsonl)
"""

import datetime
import json
import os
import re

from oca_common import paths

from .. import jsonl


def _key(reason):
    """The reason without its numbers, so 'score 38 under 45' and 'score 41 under 45' count as one reason."""
    return re.sub(r'[-+]?\$?[\d.,]+%?', '#', reason or '').strip()


def objects(day, ledger, outcomes=(), mode='virtual', core='public', list_stamp='', node=None):
    root = 'journal:%s:%s:%s' % (day, mode, core)
    now = datetime.datetime.now(datetime.timezone.utc)
    refusals = {}
    for r in ledger:
        if r.get('event') != 'refused':
            continue
        reason = r.get('reason') or r.get('why') or ''           # (the shorts ledger says 'why')
        k = (r.get('product', ''), _key(reason))
        d = refusals.setdefault(k, {'reason': reason, 'first_time': r.get('time', ''), 'count': 0})
        d['count'] += 1
    entered = {(r.get('intent') or {}).get('product') for r in ledger if r.get('event') == 'placed'
               and (r.get('intent') or {}).get('purpose') == 'entry'}
    entered |= {r.get('spot') for r in ledger if r.get('event') == 'entry_placed'}     # shorts
    from oca_trader.ledger import Ledger    # noqa: F401 (the trades come from the report code)
    out = [jsonl.make('JournalDay', root, time=now, node=node, src='ledger', day=str(day), mode=mode, core=core,
                      narrative='The %s trader journal of %s.' % (mode, day))]
    for (pid, key), d in sorted(refusals.items()):
        out.append(jsonl.make('Refusal', '%s:refusal:%s:%s' % (root, pid, re.sub(r'\W+', '_', key)[:60]), root,
                              time=now, node=node, src='ledger', product_id=pid, reason=d['reason'],
                              first_time=d['first_time'], count=d['count'],
                              narrative='%s refused %d times: %s' % (pid, d['count'], d['reason'])))
    missed = []
    for o in outcomes:
        pid = o.get('Product')
        won = str(o.get('Outcome', '')).startswith('Win')
        if won and pid not in entered:
            why = '; '.join(sorted({d['reason'] for (p, _), d in refusals.items() if p == pid})) or 'never planned'
            missed.append(pid)
            out.append(jsonl.make('Missed', '%s:missed:%s' % (root, pid), root, time=now, node=node,
                                  src='validation', product_id=pid, outcome=o.get('Outcome'),
                                  net_pct=o.get('Net_Pct'), why_not=why,
                                  pick=('cip:%s:run:%s:pick:%s' % (day, list_stamp, pid)) if list_stamp else '',
                                  narrative='%s won %s on the list but was not traded: %s' % (
                                      pid, o.get('Net_Pct'), why)))
    from oca_trader.report import day_trades
    trades, total = [], {'Net': 0.0, 'Fees': 0.0}
    try:
        from oca_trader.ledger import Ledger as L
        import tempfile
        with tempfile.NamedTemporaryFile('w', suffix='.jsonl', delete=False) as f:
            for r in ledger:
                f.write(json.dumps(r) + '\n')
            tmp = f.name
        trades, total = day_trades(day, L(tmp), None)
        os.unlink(tmp)
    except Exception:            # noqa: BLE001 - a ledger the report cannot read still gets its refusals
        pass
    reasons = {}
    for (_, key), d in refusals.items():
        reasons[key] = reasons.get(key, 0) + d['count']
    top = [k for k, _ in sorted(reasons.items(), key=lambda kv: -kv[1])[:5]]
    out.append(jsonl.make(
        'Scorecard', root + ':scorecard', root, time=now, node=node, src='ledger+validation', trades=len(trades),
        wins=sum(1 for t in trades if t.get('Result') == 'Win'), net=total.get('Net'), fees=total.get('Fees'),
        refused=sum(d['count'] for d in refusals.values()), missed_wins=len(missed),
        picks_won=sum(1 for o in outcomes if str(o.get('Outcome', '')).startswith('Win')), picks=len(outcomes),
        top_reasons=top,
        narrative='%d trades (%d won), net %s; %d refusals, mostly: %s; %d winning picks not traded.' % (
            len(trades), sum(1 for t in trades if t.get('Result') == 'Win'), total.get('Net'),
            sum(d['count'] for d in refusals.values()), '; '.join(top[:3]) or 'none', len(missed))))
    return out


def loss_objects(day, losses, mode='virtual', core='public', node=None):
    root = 'journal:%s:%s:%s' % (day, mode, core)
    now = datetime.datetime.now(datetime.timezone.utc)
    out = []
    for r in losses:
        n = r['id'].rsplit(':', 1)[-1]
        out.append(jsonl.make(
            'LossReview', '%s:loss:%s:%s' % (root, r['product'], n), root, time=now, node=node, src='loss_review',
            product_id=r['product'], side=r.get('side'), entry_style=r.get('entry_style'),
            exit_plan=r.get('exit_plan'), entry_time=r.get('entry_time'), exit_time=r.get('exit_time'),
            avg_entry=r.get('avg_entry'), avg_exit=r.get('avg_exit'), net=r.get('net'), net_pct=r.get('net_pct'),
            btc_move_pct=r.get('btc_move_pct'), regime=(r.get('regime') or {}).get('state') or '',
            weekend=bool(r.get('weekend')), causes=r.get('causes') or [], news_count=len(r.get('news') or []),
            final=bool(r.get('final')), review=r['id'], narrative=r.get('narrative') or ''))
    return out


def feed_day(day, mode='virtual', core='public', env=None):
    trading = paths.folder('trading', env)
    led = os.path.join(trading, 'coinbase', mode, '%s.jsonl' % day)
    ledger = [json.loads(x) for x in open(led) if x.strip()] if os.path.exists(led) else []
    val = os.path.join(paths.folder('screeners', env), 'cip', 'validation', 'cip_validation_%s.csv' % day)
    outcomes = []
    if os.path.exists(val):
        import pandas as pd
        outcomes = pd.read_csv(val, float_precision='round_trip').to_dict(orient='records')
    from oca_trader import loss_review
    losses = loss_review.load_records(loss_review.losses_dir(trading, mode) / ('%s.jsonl' % day)).values()
    return jsonl.append('journal', day, objects(day, ledger, outcomes, mode, core) +
                        loss_objects(day, sorted(losses, key=lambda r: r['id']), mode, core), env)
