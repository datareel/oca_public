# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
python3 -m oca_regression fit cip|trader [--mode virtual]    fit and write var/oca_regression/<model>/corrections.json
python3 -m oca_regression show cip|trader                    the current corrections and findings
python3 -m oca_regression backtest [--warmup 7]              walk-forward check of the CIP fit
"""

import argparse
import json
import sys

from . import backtest, cip_model, store, trader_model


def main(argv=None):
    p = argparse.ArgumentParser(prog='python3 -m oca_regression')
    sub = p.add_subparsers(dest='cmd', required=True)
    for c in ('fit', 'show'):
        s = sub.add_parser(c)
        s.add_argument('model', choices=['cip', 'trader'])
        s.add_argument('--mode', default='virtual')
    b = sub.add_parser('backtest')
    b.add_argument('--warmup', type=int, default=7)
    args = p.parse_args(argv)
    data = store.default_data_dir()
    if args.cmd == 'fit':
        doc = cip_model.fit(data) if args.model == 'cip' else trader_model.fit(data, args.mode)
        path = store.write(args.model, doc, data)
        for f in doc['findings']:
            print('[%s] %s: %s' % (f['severity'], f['area'], f['text']))
        print('written: %s' % path)
    elif args.cmd == 'show':
        doc, why = store.read(args.model, data)
        if not doc:
            print(why)
            return 1
        for f in doc['findings']:
            print('[%s] %s: %s' % (f['severity'], f['area'], f['text']))
    else:
        out = backtest.run(data, args.warmup)
        out.pop('per_day')
        print(json.dumps(out, indent=1))
    return 0
