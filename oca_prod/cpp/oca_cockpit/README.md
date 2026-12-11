# oca_cockpit

One window that shows where every OCA account stands and what every trader is doing, in real time (OSA's
osa_cockpit carried over). It never talks to Coinbase; its trading actions are files the trader works on its next cycle. On top: the clock (ET), how fresh
the CIP list, prices and process check are, the regime, "Are we making money?" (the live account, else NOT TRADING
LIVE YET), red lines for a tripped kill switch, a refused settings file, a manager not running or broker errors, and
one card per account (production live / live preview / virtual / virtual futures, each dev core's). Tabs: Positions
now, Working orders, Today, Refusals, Round trips, Days, Health.

| | |
|---|---|
| Status | production |
| Language | C++17, wxWidgets 3.3 (static) |
| Builds | `oca_cockpit` -> cpp/bin/oca_cockpit |
| Runs from | by hand: `cpp/bin/oca_cockpit [--data DIR] [--every SEC] [--dump]` |
| Reads | `trading/coinbase/<mode>/` (today's ledger, account.json), `trading/KILL`, `screeners/cip/trader/cip_trader.json`, `cip_trader_trades.csv`, `cip_trader_days.csv`, `proc/trader_cycle*.last`, `var/oca_market/products/<day>.jsonl` (prices), `proc/oca_process_check.json`, `var/*_manager*/heartbeat` + `state.json`, `var/oca_market/regime.json`, `var/oca_settings_problems.json`, the same under each dev core |
| Writes | only on a confirmed trading action: `trading/coinbase/<mode>/human/controls.json`, `human/commands/<id>.json`, `db/monitor/human_actions.jsonl` |
| Development version | none (OSA's osa_cockpit is the model) |

## Files

| File | What it is for |
|---|---|
| oca_cockpit.cpp | the window: the painted top (clock, verdict, alarms, account cards), the tabs, the 10 second refresh, --dump |

## Build and test

    automate/oca_build.sh oca_cockpit
    cpp/bin/oca_cockpit --dump        # the same as text (needs a display: a headless one is fine)

## Notes

The data model is cpp/ocamon/cockpit_model.h. Open positions' average buy and P&L are estimates from the filled entry
buys in account.json and the newest products snapshot (every 5 minutes). The live account shows once its
trading/coinbase/live/ folder exists; live preview counts the orders Coinbase checked.


Trading actions (cpp/ocamon/trader_actions.h): right click a position or a working order for the coin's (block, size
factor, cancel buys or this buy, raise the stop, sell now, trade by hand), an account card for the day's (pause /
resume entries, cancel every buy). Each asks to confirm with a reason; the trader does it on its next cycle.
