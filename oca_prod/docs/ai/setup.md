# Setting up a node

Rules: [AGENTS.md](../../AGENTS.md) section 1. References: [../../automate/README.md](../../automate/README.md),
[../../bash/env/set_vars.sh](../../bash/env/set_vars.sh), [../../data/flags/README.md](../../data/flags/README.md).

## 1. Folders

| Folder | What | Created by |
|---|---|---|
| `$OCA_DATA` (default `~/oca_data`) | market data, model runs, the cores, ledgers, databases, logs | `automate/oca_prod_install.sh --root` and the jobs |
| `$OCA_DATA/etc/oca.env` | node settings, `NAME=value` lines (a variable already set wins) | the person |
| `~/.config/oca/` | the launcher config, the encrypted key store `keys/` (oca_keys), alert settings | the person (and the launcher's first run) |
| `~/.drsecrets/` | the optional encrypted secrets database ([data-connections.md](data-connections.md)) | the person |

    mkdir -p ~/.config/oca && chmod 700 ~/.config/oca

## 2. Environment

Every script sources `bash/env/set_vars.sh`: it sets `OCA_HOME` (the checkout), `OCA_DATA` (= `OCAdata`), the data
folders (`OCAetc`, `OCAlogs`, `OCAcores`, ...) and `TZ=America/New_York`, then reads `$OCA_DATA/etc/oca.env`.

| Variable (oca.env) | When |
|---|---|
| `OCA_NODE=name` | a name for this node in logs and checks |
| `OCA_TRADER_MODE=virtual` | the default; `paper` uses the live Coinbase book with simulated fills (production core only) |
| `OCA_UPLOAD=0` | no website upload (the default for anyone but the site's owner) |
| `OCA_OSA_BUS=/path` | optional: an OSA event bus on the same node |

## 3. The data root

    automate/oca_prod_install.sh --root ~/oca_data              # dry run: what it would create
    automate/oca_prod_install.sh --root ~/oca_data --apply      # flag templates; never overwrites a flag

`--apply` also merges the crontab block (`automate/oca_prod.crontab`): show the block to the person first. Leave it
out for a first test by running jobs by hand (section 4).

## 4. First runs, no keys

    . bash/env/set_vars.sh
    automate/oca_run.sh market_follow        # Coinbase public products, candles, books; the market regime
    automate/oca_run.sh cip                  # one CIP run: screeners/cip/ (the list, entries, stops, targets)
    automate/oca_run.sh trader               # one virtual trader cycle on that list
    automate/oca_run.sh tam                  # TAM swing list + its virtual hold book (fam: long holds)
    automate/oca_run.sh news                 # the free RSS and status feeds
    cpp/bin/oca_ops check                    # what ran, what is late

`automate/oca_run.sh` is the one entry point for every job (its header lists them); one run per job at a time, logs
in `$OCAlogs/<job>_<date>.log`.

## 5. Cores

A core is one complete trading setup (settings, lists, ledgers, virtual account) under `$OCA_DATA/cores/NAME/`; the
production core is the main root.

    cpp/bin/oca_cores list
    cpp/bin/oca_cores init test1 --base public        # a dev core from the production one, virtual only
    automate/oca_run.sh --core test1 cip
    cpp/bin/oca_cores scoreboard                      # cores compared on the same market data
    automate/oca_core.sh list                         # the cores and their managers
    automate/oca_core.sh add test1                    # dry run: the managers it would start (--apply to do it)

A core is added, changed or taken out with no restart ([../NO_RESTART.md](../NO_RESTART.md)).

Adding, promoting and removing cores are trading decisions: the person's (AGENTS.md rule 5).

## 6. The process managers

The managers run the jobs on their schedules: `oca_cip_manager` (CIP every 15 minutes, the daily jobs),
`oca_trader_manager`, `oca_hold_manager --model tam|fam`, `oca_news_manager`. Cron only runs their `ensure` lines;
the production CIP manager keeps the others in the live managers list `$OCA_DATA/etc/oca_managers.list` running
(`automate/oca_managers.list` is its template). A manager follows a new build of itself at its first quiet moment.
The CIP manager writes the daily P/L report at 23:59 (`$OCA_DATA/var/oca_pl_report/latest.md`).

    automate/oca_cip_manager.sh status
    automate/oca_cip_manager.sh ensure      # what the cron line runs every minute

Adding the cron block changes the node: show it to the person first. On a two-node setup, `DRTRADE_GATE` (a
command) decides which node runs the managers.

## 7. Done when

`cpp/bin/oca_ops check` shows the managers running and no late job, `$OCA_DATA/screeners/cip/` has today's list and
`cpp/bin/oca_trader status --mode virtual` shows the account.
