# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
python3 -m oca_patterns study [--coins 40] [--days 30]   detect the setups on the most traded Coinbase coins' hourly
                                                        bars, measure the outcomes, print the summary and write
                                                        $OCA_DATA/var/oca_patterns/study.json (+ detections.jsonl)
"""

import argparse
import datetime
import json
import os
import sys

from oca_common import paths

from . import study


def main(argv=None):
    p = argparse.ArgumentParser(prog='python3 -m oca_patterns')
    p.add_argument('cmd', choices=['study'])
    p.add_argument('--coins', type=int, default=40)
    p.add_argument('--days', type=int, default=30)
    args = p.parse_args(argv)
    from oca_apis import records
    from oca_apis.providers import registry
    from oca_cip.marketdata import to_ohlcv
    from oca_market.bars import BarStore, to_frame
    md = registry.MarketData()
    prods = [r for r in md.products('USD', order=['coinbase'])
             if not records.is_stablecoin(r['product_id']) and not r.get('trading_disabled')][:args.coins]
    store = BarStore(md)
    end = datetime.datetime.now(datetime.timezone.utc)
    start = end - datetime.timedelta(days=args.days)
    frames = {}
    for r in prods + [{'product_id': 'BTC-USD'}]:
        try:
            frames[r['product_id']] = to_ohlcv(to_frame(store.candles(r['product_id'], 'ONE_HOUR', start, end)))
        except Exception as error:   # noqa: BLE001 - a coin without bars is left out
            print('no bars for %s: %s' % (r['product_id'], error), file=sys.stderr)
    rows = study.collect(frames, frames.get('BTC-USD'))
    summary = study.summarize(rows)
    out = os.path.join(paths.folder('var'), 'oca_patterns')
    os.makedirs(out, exist_ok=True)
    with open(os.path.join(out, 'detections.jsonl'), 'w') as f:
        for r in rows:
            f.write(json.dumps(r) + '\n')
    with open(os.path.join(out, 'study.json'), 'w') as f:
        json.dump({'generated': end.isoformat(timespec='seconds'), 'coins': len(frames), 'days': args.days,
                   'summary': summary}, f, indent=1)
    for line in study.narrative(summary):
        print(line)
    # the Patterns DB feed: written in DEV only when flags/dev_databases marks patterns standalone (oca_db.jsonl)
    from oca_db.feeds import patterns as feed
    written = sum(n for _, n in feed.feed(rows))
    print('patterns feed: %d new objects' % written)
    return 0
