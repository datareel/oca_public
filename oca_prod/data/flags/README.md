# flags

Templates of OCA's data and website flag files (owner 11/19, OSA's design: osa_data/flags and osa_data/website).
automate/oca_data_flags.sh reads the live ones in the main data root; these copies are copied there by hand when
personal switches OCA over (never by a script), and edited there to switch who downloads, writes or uploads.

| | |
|---|---|
| Status | templates (not installed) |
| Read by | automate/oca_data_flags.sh (oca_run.sh before every job; the upload script when the pages come) |
| Goes to | `$OCA_DATA/flags/primary_download`, `$OCA_DATA/flags/writers/<folder>`, `$OCA_DATA/website/<site>.updaters` |

## Files

| File | What it is for |
|---|---|
| primary_download | goes to flags/primary_download: the one repo that runs the primary data download (oca_prod) |
| writers.screeners | goes to flags/writers/screeners: who writes the screener reports |
| writers.trading | goes to flags/writers/trading: who writes the trader ledgers and accounts |
| writers.var | goes to flags/writers/var: who writes the caches, feeds, cones and news store |
| writers.db | goes to flags/writers/db: who writes the object databases |
| writers.etc | goes to flags/writers/etc: who writes the settings |
| writers.profiles | goes to flags/writers/profiles: who writes the profiles' watch lists and reports |
| writers.cores | goes to flags/writers/cores: who writes the core registry and the dev cores' roots |
| writers.logs | goes to flags/writers/logs: who writes the logs |
| writers.proc | goes to flags/writers/proc: who writes the process states |
| writers.all_crypto | goes to flags/writers/all_crypto: who writes the update-time files the site status pages read (and uploads them) |
| public.updaters | goes to website/public.updaters: who updates the public site (open_crypto until the switch) |
| internal.updaters | goes to website/internal.updaters: who updates the internal site (open_crypto until the switch) |

## Install (owner, at the switch)

    mkdir -p ~/oca_data/flags/writers ~/oca_data/website
    cp data/flags/primary_download ~/oca_data/flags/
    for f in data/flags/writers.*; do cp "$f" ~/oca_data/flags/writers/"${f##*/writers.}"; done
    cp data/flags/*.updaters ~/oca_data/website/
