# oca_common

What every OCA package uses: the paths from set_vars.sh, the data flags (PROD primary, DEV read only), the 24/7 clock (OCA day = US Eastern calendar day,
23:55 ET flatten, plan day, weekends, DST-aware day bounds), JSON settings files with defaults and atomic writes,
and logging with ET stamps and the node name. Standard library only.

| | |
|---|---|
| Status | being built |
| Language | Python 3.9+ (standard library) |
| Runs from | imported by every OCA package |
| Reads | the environment (set_vars.sh), settings files |
| Writes | settings files (`save`), logs under `$OCA_DATA/logs` |
| Production version | oca_prod cpp/oca_common (same day rules and settings keys) |
| Development version | open_crypto python/oca_cip/oca_cip/daytrade.py `trading_day` (reference only) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| paths.py | data root, folders, database folders, node, core: from OCA_DATA and the set_vars names |
| clock.py | OCA day, flatten time, plan day (today / tomorrow), weekend flag, day bounds, ET stamps |
| settings.py | load JSON settings over defaults, save atomically |
| flags.py | the data flags: primary download, folder writers, dev_databases (read only / standalone), website updaters, data_updates.log |
| model_settings.py | live model settings files etc/oca_cip.json, oca_tam.json, oca_fam.json: read every run, flags over file over defaults, a bad file refused whole (ERROR line, var/oca_settings_problems.json, process check WARN) |
| settings_files.py | the settings window's other files: etc/oca_cip.json, oca_tam.json, oca_fam.json and the process managers' files; catalog (help, kinds, defaults), checks, saves with a note + backup + db/settings/changes.jsonl record, restore, impact lines; `catalog` exports the JSON oca_prod's C++ settings window reads |
| logsetup.py | a logger with ET time stamps and the node name, to stderr and a file under logs/ |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | unit tests (run by automate/tests/run_tests.sh) |

## Build and test

    automate/tests/run_tests.sh oca_common
