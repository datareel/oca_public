# Copyright (c) 2022-2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
"""
oca_apis: the OCA API stack. Models and traders never call a vendor directly; they ask a provider or a broker
from the registries here, named by settings (`data_api`, `api`), the same names as oca_prod cpp/oca_apis.

  http.py        JSON over HTTPS (standard library), retries, per-host rate budgets, no URLs or keys in logs
  keys.py        API keys from the environment only (filled from the EPDB secrets database by automate/oca_keys.sh); never printed or logged
  records.py     the shared record layouts (column order) for products, candles, books and tickers
  providers/     market data: coinbase (primary), kraken and coingecko (backups), with fallback
  brokers/       trading: virtual and coinbase, the order / fill records, the live gate

NOTICE: Any program included in this distribution is only for data analysis. It is not financial advice.
"""
