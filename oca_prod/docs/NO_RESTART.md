# Changes with no restart

personal 12/23/2026: "For OCA we should be able to add, change, or remove a core without a restart. Lets look at all
setting, core, modules, key, etc that requires a restart now and fix it so no restart is required."

Every OCA job is a new program run (`automate/oca_run.sh`, started by a manager), so anything a job reads is live
from its next run. Only the long-running programs (the process managers, the replication hub, the windows) can hold
something from their start. This page lists what a running OCA picks up by itself, and how.

## Cores

| Change | How | Picked up |
|---|---|---|
| Add a core | `automate/oca_core.sh add NAME [--hold] --apply` (dry run without `--apply`): `oca_cores init` + its CIP and virtual trader managers (`--hold`: TAM and FAM) in `$OCA_DATA/etc/oca_managers.list` | the supervisor starts them within a minute (`--now`: at once) |
| Take a core out | `automate/oca_core.sh remove NAME --apply`: its lines stay in the list as `#off YYYY-MM-DD: ...`; data, registry entry and settings stay | the supervisor stops its managers within a minute, each after its running job |
| Bring a core back | `automate/oca_core.sh add NAME --apply`: the lines it had | within a minute |
| Change a core's settings | core.json (agent windows, model, budget), `etc/*.json`, trade settings: edit, or the settings window | the next run of each job |
| Change a core's managers (TAM / FAM on or off, another trader mode) | edit `$OCA_DATA/etc/oca_managers.list` | within a minute: a line taken out is stopped, a new line is started, options in another order are the same line |
| See the cores | `automate/oca_core.sh list` | |

The live list is `$OCA_DATA/etc/oca_managers.list`; `automate/oca_managers.list` in the repository is the template the
first `oca_core.sh` change copies from (until then the supervisor reads the template). The list syncs to the backup
node with the rest of `etc/`, and `automate/oca_ha.sh` reads the same list. A list with no manager line stops nothing.

## Settings, modules and keys

| Item | Before 12/23 | Now |
|---|---|---|
| CIP / TAM / FAM model settings (`etc/oca_cip.json`, `oca_tam.json`, `oca_fam.json`) | live | live (every run) |
| Trader settings (`trade_settings*.json`), live switch, limits | live | live (every cycle) |
| Manager schedules (`etc/oca_*_manager.json`) | live | live (the manager reads a changed file within a second; `reload` forces it) |
| The supervisor's off switch (`etc/oca_supervise.off`) | read only when the production CIP manager started | read every minute |
| Node settings in `etc/oca.env` (upload, mail, key unlock settings such as `OCA_KEYS_RSA`) | a manager carried the values from its start into every job | the file wins for every name it set, a line taken out drops its variable; a variable set by hand still wins |
| Keys in the key store (`oca_keys set`) and the secrets database | live | live (each job opens the store) |
| A new build of a job program (trader, models, news, ...) | live | live (the next run starts the new file) |
| A new build of a manager (`oca_*_manager`) | `automate/oca_restart_managers.sh` | the manager starts itself again into the new file at its first quiet moment (no job running): same pid, no slot runs twice, a pause carries over; `"reload_on_update": false` in its config keeps the old program |
| Replication databases (`flags/replicate`) | live | live (every pass) |
| Replication target (`db/objrepl/hub/objrepl.conf`, both roles) | read at the hub's start | a changed file that loads opens the node again on it (a bad one is logged, the last good one stays) |
| A new core in the windows' core pickers (settings, trades, models, manual trade, trader flow, records) | the window had to be opened again | appears within 30 s; the cockpit reads the cores every refresh |

## What still needs a restart, and why

- **The CIP manager's command-line identity** (its `--core`, `--model`, `--api`, `--mode`) is what a manager *is*;
  changing it is taking one line out and adding another, which the supervisor does with no restart of anything else.
- **The production CIP manager itself** is started by its cron line, not by the list (it runs the supervisor); it
  follows its own program updates like the others.
- **Environment variables given to a manager by hand** at its start (not from `oca.env`) stay as given: a variable set
  by hand wins over the file by design.
- **The OSA event bus folder** (`OCA_OSA_BUS`) is a path the CIP manager watches from its start; it is set by
  `set_vars.sh`, not a setting.
- **System packages** (DRCM, DRLB, EPDB) are RPM installs with their own services, outside OCA.
