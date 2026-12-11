# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
python3 -m oca_analogs list [--reports DIR] [--k 10]   picks like each one of the current day trade list
python3 -m oca_analogs backtest [--k 10]                walk-forward (past days only): does the analogs' average sort the picks?
"""

import argparse
import csv
import json
import os
import sys

from oca_common import paths

from . import search


def main(argv=None):
    p = argparse.ArgumentParser(prog='python3 -m oca_analogs')
    p.add_argument('cmd', choices=['list', 'backtest'])
    p.add_argument('--reports', default=os.path.join(paths.folder('screeners'), 'cip', 'reports'))
    p.add_argument('--k', type=int, default=10)
    args = p.parse_args(argv)
    corpus = search.load_corpus(paths.data_root())
    if args.cmd == 'backtest':
        print(json.dumps(search.backtest(corpus, args.k), indent=1))
        return 0
    with open(os.path.join(args.reports, 'cip_daytrade_top10.csv')) as f:
        rows = list(csv.DictReader(f))
    sc = search.scales(corpus)
    for r in rows:
        res = search.nearest(r, corpus, args.k, sc)
        print('%-12s %s' % (r['Product'], res['summary']))
    return 0
