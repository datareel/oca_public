# python

The OCA Python packages. Phases 1 to 9 have oca_common, oca_apis, oca_market, oca_cip, oca_cores, oca_trader, oca_hold, oca_tam, oca_fam, oca_db, oca_regression, oca_cone, oca_news, oca_patterns, oca_analogs, oca_ops and oca_managers (claude_code_docs `OCA_PUBLIC_PLAN_20261118.md` section 3). The process managers
start the jobs (automate/oca_*_manager.sh); cron runs only their ensure checks.
Each package name matches its oca_prod `cpp/` directory.

| | |
|---|---|
| Status | being built |
| Language | Python 3.9+ (pandas in oca_market and the models) |
| Runs from | `PYTHONPATH` = this folder (set_vars.sh sets it) |

## Directories

| Directory | What it is for |
|---|---|
| oca_analogs/ | picks like this one: the nearest past validated picks and how they did |
| oca_apis/ | the API stack: http, keys, record layouts, data providers, brokers and the live gate |
| oca_cip/ | the CIP model (Coins In Play): universe, signals, day trade top 10, reports, public pages |
| oca_common/ | paths, the 24/7 clock, settings files, logging (standard library only) |
| oca_cone/ | the crypto forecast cone: outcome bands at 1 h, 4 h, 12 h and the flatten, kept only where it beats the volatility cone |
| oca_cores/ | the model core registry (production and dev cores, stages, DEV virtual only) |
| oca_news/ | crypto news: free sources, coin matching, rule ratings, hot list, news learning |
| oca_ops/ | the process check: job ages, kill switch, virtual account, log errors, disk |
| oca_patterns/ | repeating setups on hourly bars (flush, reclaim, hold and break, breakout) and their measured outcomes |
| oca_regression/ | how the CIP picks and the trader miss: bounded corrections, findings, walk-forward backtest |
| oca_tam/ | crypto TAM: the best 10 swing trades (days to months) on the hold plan engine |
| oca_keys/ | OCA's encrypted key store (oca_prod cpp/oca_keys twin, `python3 -m oca_keys`): EPDB through epdb_auth_tool, the KMS / vault / command / smart card unlock, where every key comes from |
| oca_winter/ | the winter book (oca_prod cpp/oca_winter twin): trend shorts, flush longs and funding shorts on the perpetual coins, and an AI core's own shorts (ai_shorts), on a virtual perps account held past midnight |
| oca_trader/ | the CIP trader on the virtual broker (DEV: virtual only), with the realistic fill model |
| oca_db/ | the database feeds: day JSONL in oca_prod's object class shape (market, CIP run, learning) |
| oca_fam/ | crypto FAM: the best 10 long holds (months or years) on the hold plan engine |
| oca_hold/ | the TAM / FAM plan engine: daily-bar cache, plan book, hour-by-hour tracking, warnings, pages |
| oca_managers/ | the process managers (cip, trader, hold tam/fam, news): schedules, one job at a time, supervision |
| oca_market/ | the bar store, sessions and peak hours |
| oca_monitor/ | the OCA Tk windows (cockpit, trader flow, trades, models, manual trade) and their launcher: oca_prod's C++ windows carried over |
