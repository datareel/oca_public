# oca_models

The OCA model outputs in one window (OSA's osa_sip, osa_news, osa_validation and osa_regression views carried over as
tabs). Read only. Tabs: CIP day trade top 10, CIP candidates, Gainers 1 h / 4 h / 24 h, Peak hours, Market, TAM top 10,
TAM plans, FAM top 10, FAM plans, Validation, Regression CIP, Regression trader, News (today). Each tab is the model's
own output file as a table (click a column to sort, type to filter); the picked row's every field shows on the right
with the coin's hourly closes of the last 7 days and the row's levels (entries and adds blue, stops red, targets and
sells green). A tab reloads when its file changes (checked every 10 seconds).

| | |
|---|---|
| Status | production |
| Language | C++17, wxWidgets 3.3 (static) |
| Builds | `oca_models` -> cpp/bin/oca_models |
| Runs from | by hand: `cpp/bin/oca_models [--data DIR] [--core NAME] [--tab NAME] [--dump]` |
| Reads | `screeners/cip/reports/` (cip_daytrade_top10.csv, cip_candidates.csv, cip_gainers_*.csv, cip_peak_hours.csv, cip_market.json), `screeners/tam/reports/`, `screeners/fam/reports/` (top10 CSV, plans JSON), `screeners/cip/validation/cip_confidence.json`, `var/oca_regression/{cip,trader}/corrections.json`, `var/oca_news/<day>.jsonl`, `var/oca_market/candles/ONE_HOUR/` (the main root's) |
| Writes | only from the Regression CIP tab's buttons: `db/regression/cip/human.json`, `frozen.json`, `db/monitor/human_actions.jsonl` |
| Development version | none (OSA's monitor views are the model) |

## Files

| File | What it is for |
|---|---|
| oca_models.cpp | the window: one table tab per output file, sort, filter, the row detail and its price chart with levels, --dump |

## Build and test

    automate/oca_build.sh oca_models
    cpp/bin/oca_models --dump          # each tab's file, rows, columns and the first row's coin, levels and prices

## Notes

A new output file is one line in Sources() (path, kind csv / jsonl / json_list / json_kv).

The Regression CIP tab turns the CIP corrections on or off in the trader, sets their strength and freezes or
unfreezes the fit (cpp/oca_trader/regression_apply.h); each asks for a reason. Off by default.
