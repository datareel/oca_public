# oca_trades

One trader's positions and results (OSA's osa_trades carried over). Its trading actions are files the trader works on its next cycle. Cards: today, open positions (value and
estimated P&L), working orders, this week, all days (closed, won, win rate, fees). Chart: net by day with the running
total. Tabs: Open positions, Working orders, Round trips, Days, and What works (trades, wins, net and per trade by
entry style, by exit mode and by how the trade ended). Refreshes every 10 seconds.

| | |
|---|---|
| Status | production |
| Language | C++17, wxWidgets 3.3 (static) |
| Builds | `oca_trades` -> cpp/bin/oca_trades |
| Runs from | by hand: `cpp/bin/oca_trades [--data DIR] [--core NAME] [--mode MODE] [--dump]` |
| Reads | `trading/coinbase/<mode>/account.json` and today's ledger, `screeners/cip/trader/cip_trader.json`, `cip_trader_trades.csv`, `cip_trader_days.csv`, `var/oca_market/products/<day>.jsonl` (prices) |
| Writes | only on a confirmed trading action: `trading/coinbase/<mode>/human/controls.json`, `human/commands/<id>.json`, `db/monitor/human_actions.jsonl` |
| Development version | none (OSA's osa_trades is the model) |

## Files

| File | What it is for |
|---|---|
| oca_trades.cpp | the window: cards, the net by day chart, the tables, What works, --dump |

## Build and test

    automate/oca_build.sh oca_trades
    cpp/bin/oca_trades --dump

## Notes

The round trips and days are the trader report's own files (the trader writes them each cycle), so the window and
the trader page always agree. The trader page summary is per mode: a mode without one shows its account only.

Trading actions (cpp/ocamon/trader_actions.h): right click an open position or a working order for the coin's
actions; Trader controls... for the day's. Today's human controls show under the tables.
