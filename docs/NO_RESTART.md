# Changes with no restart

The owner, 12/23/2026: "For OCA we should be able to add, change, or remove a core without a restart." oca_prod's
docs/NO_RESTART.md lists how the production C++ OCA picks up every change by itself. This page is the development
(Python) version's part of it.

Every OCA job is a new program run (`automate/oca_run.sh`, started by a manager), so anything a job reads is live from
its next run. Only the long-running programs (the process managers and the windows) can hold something from their
start.

| Item | Picked up |
|---|---|
| A core's settings (core.json, `etc/*.json`, trade settings) | the next run of each job |
| Manager schedules (`etc/oca_*_manager.json`) | within a second (the manager reads a changed file; `reload` forces it) |
| Keys in the key store (`python3 -m oca_keys set`) | each job opens the store |
| A new version of a job's code (models, trader, news, ...) | the next run starts the new files |
| A new version of the managers' own code (`python/oca_managers/`, `python/oca_common/`) | the manager starts itself again into it at its first quiet moment (no job running or queued): same pid, no slot runs twice, a pause carries over; `"reload_on_update": false` in its config keeps the old code |
| A new core in the windows' core pickers (trades, models, manual trade, trader flow, journal, picks, learn) | appears within 30 s, and a core's label follows its core.json; the cockpit reads the cores every refresh |

oca_prod only: the live managers list and its supervisor (`automate/oca_core.sh`, `oca_supervise.sh`,
`etc/oca_managers.list`), the live `etc/oca.env` node settings (the development version's `bash/env/set_vars.sh`
reads no oca.env: every value is preset in the environment), and the replication hub's configuration reload. The
development version's managers are started by hand or by `automate/oca_public_dev.crontab`.
