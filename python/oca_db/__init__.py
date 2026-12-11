# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_db: the Python side of the OCA object databases. oca_prod owns the databases (DataReel 7.4 object databases,
cpp/oca_db/FORMAT.md); oca_public writes day-organized JSONL in exactly their class shape, and oca_prod imports it
day by day. Replication is off (owner 11/18).

  spec.py      every class: id, database, parent class, members and their types (FORMAT.md + the classes proposed here)
  jsonl.py     the feed files: $OCA_DATA/var/oca_db/<database>/<YYYY-MM-DD>.jsonl, written and read with the spec
  feeds/       builders: cip (a CIP run's outputs), learn (the trader ledgers)
  cli.py       python3 -m oca_db feed cip|learn ... | check FILE
"""
