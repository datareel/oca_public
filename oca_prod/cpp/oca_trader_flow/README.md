# oca_trader_flow

One trader's day, live, one lane per coin (OSA's osa_trader_flow carried over). Read only: it never places, cancels or
changes anything. A lane shows the coin's state (Held, Exiting, Working, Closed, Cancelled, Refused), entry and exit
mode, held, average buy, the day's net and the last refusal, and its 00:00-24:00 ET timeline: the 5 minute price line,
the plan levels (buy start and add blue, stop red, targets green), buys and sells placed (hollow) and filled (solid),
cancels, refusals, downtrend flags and the flatten. Click a lane to filter the event log; hover for the events. The
slider replays the day up to any minute; Live follows the ledger every 5 seconds.

| | |
|---|---|
| Status | production |
| Language | C++17, wxWidgets 3.3 (static) |
| Builds | `oca_trader_flow` -> cpp/bin/oca_trader_flow |
| Runs from | by hand: `cpp/bin/oca_trader_flow [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--at HH:MM] [--dump]` |
| Reads | `trading/coinbase/<mode>/<day>.jsonl`, `account.json` (today), `trading/KILL`, `screeners/cip/trader/cip_trader.json` + `cip_trader_trades.csv`, `var/oca_market/candles/FIVE_MINUTE/<day>/<coin>.jsonl` (the main root's) |
| Writes | only on a confirmed trading action: `trading/coinbase/<mode>/human/controls.json`, `human/commands/<id>.json`, `db/monitor/human_actions.jsonl` |
| Development version | none (OSA's osa_trader_flow is the model) |

## Files

| File | What it is for |
|---|---|
| oca_trader_flow.cpp | the window: root / mode / day pickers, the header, the lanes, the replay slider, the event log, --dump |

## Build and test

    automate/oca_build.sh oca_trader_flow
    cpp/bin/oca_trader_flow --dump              # the lanes as text (needs a display: a headless one is fine)

## Notes

The data model is cpp/ocamon/flow_model.h.

Trading actions (cpp/ocamon/trader_actions.h): right click a lane for the coin's actions; Trader controls... for the
day's (pause / resume entries, cancel every buy, trade by hand). Today's human controls show in the header.
