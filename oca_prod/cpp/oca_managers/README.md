# oca_managers

The OCA process managers (owner 11/19: the model cycles run under managers, C++ in production and Python in
oca_public; cron keeps only their `ensure` lines). One manager runs one schedule, one child job at a time, 24/7 on
US Eastern wall-clock time, and every child is `automate/oca_run.sh [--core NAME] JOB`, so the jobs' own locks and
refusals (the trader's paper / live gate) stay in charge. Names, config keys, files and slots are oca_public's
python/oca_managers/manager.py (automate/tests/managers_parity.py compares the schedules on a fake clock).

| | |
|---|---|
| Status | in production (12/04: one cron ensure line, the production CIP manager, which runs automate/oca_supervise.sh once a minute for the managers in automate/oca_managers.list); schedules parity-tested; phone alerts since 11/23 |
| Language | C++17 |
| Builds | `oca_cip_manager`, `oca_trader_manager`, `oca_hold_manager`, `oca_news_manager` -> cpp/bin (one source) |
| Runs from | automate/oca_<cip, trader, hold, news>_manager.sh ensure (cron), or by hand: start, stop, status, run JOB, pause, resume, reload, plan |
| Reads | `$OCA_DATA/etc/<manager>.json` (etc/oca_hold_manager/<model>.json), the CIP plan's Trading_Day (trader), the core registry |
| Writes | `$OCA_DATA/var/<manager>[/<model> or /<api>/<mode>]/` (lock, state.json, history.jsonl, control/, heartbeat, stopped), `logs/<manager>.log`, `logs/<manager>_<job>_<YYYYmmdd>.log`; alerts.json and ensure_starts.json in the state folder |
| Hourly report | the news manager runs hourly_report at :01 (production default; oca_run.sh) |
| Alerts | production core only: one Pushover push (automate/oca_alert_push.sh, in the background) when a job fails 3 times in a row (rc not 0 / 2), when `ensure` finds the manager hung, or has to start it twice in 10 minutes; at most one per manager and reason every 30 minutes; one push when a failing job is ok again |
| Development version | oca_public python/oca_managers |

## Files

| File | What it is for |
|---|---|
| manager.h | the managers: config defaults and checks, the slots of each manager, chains, catch-up, the trader's cycle rules, controls, state and history, the fake clock |
| oca_managers.cpp | the command line (ensure, start, stop, status, reload, run, pause, resume, plan), cores, the trader unit |
| self_update_test.cpp | a manager starts itself again into a new build (12/23/2026): never while a job runs or a chain waits, once at a quiet moment, off with reload_on_update false, a failed exec is not tried again |
| supervise_test.cpp | the production CIP manager's supervisor: automate/oca_supervise.sh once per wall-clock minute, never two at once, none while stopping, none without supervise_argv, state.json "supervise" |
| manager_alert_test.cpp | the phone alerts: 3 failures in a row alert once, quiet 30 min, recovery push, rc 2 is no failure, the push holds none of the manager's files |
| event_bus_test.cpp | the CIP manager's OSA event bus watch (12/08/2026): the wake file at start runs nothing, a newer one runs event_wake once, a wake during a job or inside event_gap_sec waits, off without event_wake and for other managers |
| job_env_test.cpp | the job environment allowlist (manager.h scrub_job_env, review 11/21): a job gets PATH, HOME, OCA* and the other allowed names only; OCA_ENV_KEEP adds names |

## Schedules (defaults)

| Manager | Slots |
|---|---|
| oca_cip_manager | market_follow every 5 min at :02; cip, cip_feed, cone_forecast every 15 min; 00:05 market_import; 00:40 validate, cone_score; 01:00 regression_fit, cone_fit, tam_cone_fit, fam_cone_fit; Sunday 02:20 patterns; 23:59 pl_report (production root); event_wake on an OSA event bus wake when the config has `event_wake: true` (gap `event_gap_sec`, 60; 12/08/2026) |
| oca_trader_manager/coinbase/<mode> | trader_cycle (and shorts_cycle when shorts_enabled) every 60 s while the plan is for today; flatten at 23:55, none from then to midnight |
| oca_hold_manager/tam, /fam | tam, tam_cone_forecast every hour at :10; fam, fam_cone_forecast every 4 hours at :20 |
| oca_news_manager | news every 15 min at :05, the process check every 15 min at :08 |

## Build and test

    cmake --build cpp/build --target oca_cip_manager oca_trader_manager oca_hold_manager oca_news_manager
    cpp/bin/oca_cip_manager plan --from UNIX --hours 24 --run-sec 40      # what would start when
    automate/tests/managers_parity.py --public <oca_public>/python --dir <scratch>

## Notes

The supervisor (12/04, personal: fold the every-minute cron jobs into the managers): only the production CIP manager (no
--core) runs it, once per wall-clock minute, next to its own jobs and also while paused: it starts
automate/oca_supervise.sh, which asks the DRCM node gate once and runs `ensure` for each line of the managers list
($OCA_DATA/etc/oca_managers.list, else the template automate/oca_managers.list), `start` for a line new since its last
run and `stop` for a line taken out (12/23/2026: cores added and taken out with no restart, automate/oca_core.sh;
logs/oca_supervise.log). A run still going after 600 s is killed. state.json has
"supervise" (running, last start / end / rc). `$OCA_DATA/etc/oca_supervise.off` turns it off (the script reads it every
minute; before 12/23 only at the manager's start).

A new build (12/23/2026, docs/NO_RESTART.md): every 10 s a manager compares its program file with the one it started
from; a new file (seen twice) makes it exec itself into it at the first quiet moment (no job, nothing queued, no
supervisor run), with the same pid and arguments; the slots already run come back from history.jsonl and a pause
carries over. `"reload_on_update": false` in the manager's config keeps the old program.
Managers set nice 10 (no longer +10 on top of the parent's, so a supervised start does not drop to 19).

A slot runs once; one missed by more than catchup_min (5) is dropped; a failed job (exit not 0 or 2) ends its chain.
`ensure` restarts a manager whose heartbeat is older than 360 s; a manager stopped by hand (the `stopped` file) stays
stopped until `start`. Paper trading needs `--mode paper` on the production core; live is refused in this version.
