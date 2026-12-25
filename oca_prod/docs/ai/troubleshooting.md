# Troubleshooting

Rules: [AGENTS.md](../../AGENTS.md) section 1. Start read-only; propose a fix, let the person approve it.

## 1. First look

    cpp/bin/oca_ops check                      # managers, last good runs, late jobs
    ls -t $OCA_DATA/logs | head                # the newest logs; grep them for ERROR
    cpp/bin/oca_selftest                       # library, clock, environment
    automate/drsecrets.sh status               # keys locked?

## 2. By area

| Symptom | Likely cause | Check |
|---|---|---|
| a job is "late" in `oca_ops check` | its manager stopped, or the cron `ensure` line is missing | `automate/oca_cip_manager.sh status`, `crontab -l` |
| `every provider failed` | network, rate limit, an exchange outage | `oca_fetch ticker --product BTC-USD --order kraken`; the `coinbase_status` news row |
| a keyed source "not configured" | its key is not in the job's environment | `drsecrets.sh check <group>`; the job's `OCA_KEYS_GROUPS` |
| `ERROR - oca_keys` | no secrets database, or it is locked | `drsecrets.sh status` |
| an empty CIP list | quiet market, or no fresh candles | the cip log; `oca_fetch candles ... --days 1` |
| a core's managers do not start | not in the live list, or `etc/oca_supervise.off` exists | `automate/oca_core.sh list`; the production CIP manager's log |
| a manager still runs the old build | a job was running, or `"reload_on_update": false` in its config | its log: "starting again into the new build" |
| the AI core does nothing | outside `windows`, cost cap reached, `agent/KILL` present, CLI not logged in | `ls cores/<core>/agent/`; the agent log |
| a window will not start | built without wxWidgets, or no display | `automate/oca_launcher.sh --check` |
| build: a missing header | a -devel package | [building.md](building.md) section 1 |
| `oca_selftest` fails "oca_env" | stray `OCA_*` variables from another setup | `env | grep ^OCA_` |

## 3. Stop and ask the person

Stop and hand back to the person, without retrying, when: a fix would edit `$OCA_DATA` by hand, change a trade
limit or a core's mode, touch a key, delete data, or when a step fails twice the same way.
