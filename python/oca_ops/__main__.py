# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""python3 -m oca_ops check [--quiet]: the process check (exit 0 PASS/INFO, 1 WARN, 2 FAIL)."""

import argparse
import sys

from oca_ops import check


def main(argv=None):
    p = argparse.ArgumentParser(prog='python3 -m oca_ops')
    p.add_argument('cmd', choices=['check'])
    p.add_argument('--quiet', action='store_true')
    args = p.parse_args(argv)
    doc = check.check()
    path = check.write(doc)
    if not args.quiet:
        for c in doc['checks']:
            print('%-5s %-16s %s' % (c['level'], c['area'], c['text']))
        print('worst: %s (%s)' % (doc['worst'], path))
    return {'FAIL': 2, 'WARN': 1}.get(doc['worst'], 0)


if __name__ == '__main__':
    sys.exit(main())
