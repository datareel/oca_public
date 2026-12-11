# env

The only place OCA paths are set. Every script sources `set_vars.sh`; Python reads the same variables through
`python/oca_common/paths.py`. Moving OCA to another node (such as the backup node) needs no code change: clone, preset
OCA_DATA if it is not `~/oca_data`, run `make_oca_dirs.sh --go`, restore the data.

| | |
|---|---|
| Status | being built |
| Language | bash |
| Runs from | sourced by every OCA script |
| Reads | the environment |
| Writes | `make_oca_dirs.sh --go` makes the `$OCA_DATA` folders |
| Production version | oca_prod bash/env/set_vars.sh (same variable names) |

## Files

| File | What it is for |
|---|---|
| set_vars.sh | sets OCA_HOME, OCA_DATA (= OCAdata), OCA_NODE, TZ, the folder variables and PYTHONPATH; presets win |
| make_oca_dirs.sh | makes the `$OCA_DATA` folders; dry run unless `--go`, never removes anything |
