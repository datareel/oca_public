# oca_managers

The OCA process managers (owner 11/18: the crons only run ensure jobs; OSA's design). One long-running manager per
model starts that model's jobs on its schedule, one at a time, with a supervisor that restarts it on a crash or a
hang; cron's every-minute `ensure` starts a manager that is gone. Names, files and schedules are shared with
oca_prod's C++ managers (its 11/18 spec).

| | |
|---|---|
| Status | being built |
| Language | Python 3.9+ (standard library) |
| Runs from | automate/oca_cip_manager.sh, oca_trader_manager.sh, oca_hold_manager.sh, oca_news_manager.sh (cron: ensure) |
| Reads | `$OCA_DATA/etc/<manager>.json` (hot reload), the day trade plan's Trading_Day (trader) |
| Writes | `$OCA_DATA/var/<manager>/` (lock, supervisor.lock, heartbeat, state.json, history.jsonl, control/), `$OCA_DATA/logs/<manager>.log`, `<manager>_<job>_<YYYYmmdd>.log` |
| Production version | oca_prod cpp/oca_managers |
| Development version | osa_public python/osa_sip/osa_sip/manager.py (the model) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| manager.py | schedules (CIP, trader, hold, news), the manager loop, job chains, catch-up, controls, supervisor, ensure / start / stop / status; the code's own update (12/23: a manager starts itself again into new code at a quiet moment, docs/NO_RESTART.md); the CIP manager's 23:59 pl_report (12/21) |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | schedules, chains, catch-up, the trader's plan and flatten rules, controls, hot reload (fake jobs), the code's own update (a real loop process) |
