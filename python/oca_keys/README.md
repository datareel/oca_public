# oca_keys

OCA's encrypted key store and where every key comes from (oca_prod cpp/oca_keys's twin, the same commands, options,
messages and exit codes; [../../oca_prod/docs/keys.md](../../oca_prod/docs/keys.md)). A key comes from the
environment first, else the EPDB database `~/.config/oca/keys/oca_keys.ehd`. No plain key file; `secret()` refuses
a trading key's name (this Python version trades virtually and reads no trading key).

| | |
|---|---|
| Status | development (12/10) |
| Language | Python 3 (standard library) |
| Builds | nothing |
| Runs from | python3 -m oca_keys init|list|set NAME|rm NAME|check|info|path|source|exec|kms|smartcard add; oca_apis.keys.load_token, oca_cores.agent.api_key and oca_market.regime read keys through key_source |
| Reads | `~/.config/oca/keys/oca_keys.ehd` (`OCA_KEYS_DB`), `oca_keys_unlock.json` beside it, through `epdb_auth_tool` |
| Writes | the same (only `python3 -m oca_keys` writes) |
| Production version | oca_prod cpp/oca_keys (automate/tests/run_oca_keys_tests.sh runs its CLI test on this twin) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| __main__.py | `python3 -m oca_keys`: the commands |
| key_source.py | secret() (the environment, then the store; trading key names refused), live_key(), record_for() |
| keystore.py | the EPDB database through epdb_auth_tool; secrets on its standard input only |
| unlock.py | the database password from a KMS, a vault or a command, through their own CLIs |
| tests/ | the unit tests (it has its own README.md) |
