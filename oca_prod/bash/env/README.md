# env

The OCA environment. `set_vars.sh` is the only place oca_prod names a path: OCA_DATA (default `~/oca_data`),
OCA_HOME (this checkout, found from the script's own place), OCA_CORE (empty = the production core), and the data
folders. Node settings go in `$OCA_DATA/etc/oca.env` as KEY=VALUE lines; a variable already set wins.

| | |
|---|---|
| Status | production (step 1) |
| Language | bash |
| Runs from | sourced by every automate/ script |
| Reads | `$OCA_DATA/etc/oca.env` |
| Writes | creates `$OCA_DATA/{etc,db,var,proc,logs,cores,screeners,profiles,trading}` when missing |

## Files

| File | What it is for |
|---|---|
| make_oca_dirs.sh | creates the data folders (sourced by set_vars.sh) |
| set_vars.sh | exports OCA_HOME, OCA_DATA = OCAdata, OCA_NODE, OCA_CORE, OCA_BIN and the OCAetc .. OCAtrading folders (oca_public's names); reads oca.env |
