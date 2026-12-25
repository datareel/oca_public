# docs

<img src="images/oca_icon/oca-icon.svg" alt="OCA" width="96" height="96">

Documents that are not one directory's README. Plans, reviews and handoffs go to claude_code_docs instead.

| | |
|---|---|
| Status | production |

## Files

| File | What it is for |
|---|---|
| DEVELOPMENT_MODEL.md | why OCA has a Python development version and a C++ production version, which to use, how code moves from one to the other |
| keys.md | OCA's encrypted key store (`cpp/bin/oca_keys`, EPDB): where every key comes from, the records, the unlock methods (password, key file, RSA, smart card, command, KMS / vault), the commands |
| LIVE_TRADING.md | live trading on your own Coinbase account: the live switch, the kill switch, the limits and throttle, trade-only keys, no telemetry, changes on your end with their warnings, the regulatory background |
| NO_RESTART.md | what a running OCA picks up with no restart (cores added / taken out, settings, oca.env, keys, new builds, the replication target, the windows' core pickers) and the few things that are not settings |
| README_FORMAT.md | the README.md format every directory follows, checked by automate/readme_check.sh |

## Directories

| Directory | What it is for |
|---|---|
| ai/ | task guides for an AI agent assisting a person: building, setup, data connections, AI cores, tests, troubleshooting (it has its own README.md) |
| agents/ | guides for AI agents: the ai_trader cores (oca_ai_trader.md) (it has its own README.md) |
| images/ | the OCA logo set every document, GUI and package uses (it has its own README.md) |
