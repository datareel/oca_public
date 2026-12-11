# oca_ops

The process check of one data root (a core's): PASS / WARN / FAIL / INFO lines for each job's last good run
(against its period), the kill switch, the virtual account, error lines in the last hour of logs and free disk.

| | |
|---|---|
| Status | being built (phase 9) |
| Language | Python 3.9+ (standard library) |
| Runs from | `automate/oca_run.sh --core dev check` (exit 0 pass, 1 warn, 2 fail) |
| Reads | `$OCAproc/<job>.last`, `$OCA_DATA/trading/`, `$OCAlogs/*.log` |
| Writes | `$OCAproc/oca_process_check.json` |
| Production version | oca_prod cpp/oca_ops |
| Development version | open_crypto python/oca_cip/oca_cip/admin_check.py (reference only) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| __main__.py | `python3 -m oca_ops check [--quiet]` |
| check.py | the checks and the JSON file |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | the check levels on a scratch root |
