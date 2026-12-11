# oca_keys

OCA's encrypted key store and where every key comes from ([docs/keys.md](../../docs/keys.md)), the same setup as
OOA's and OSA's (owner 12/10/2026: "OOA, OCA, and OSA should be the same setup for keys"; ported from ooa_prod
`cpp/src/keys`). A key comes from the environment first (drsecrets.sh on the nodes that run it), else the EPDB
database `~/.config/oca/keys/oca_keys.ehd`. No key is ever kept in a plain text file as shipped; the data, news and
model key lookup (`secret()`) refuses a trading key's name; the broker code reads the Coinbase trade key through
`live_key()` only (cpp/oca_apis/cdp_auth.h).

| | |
|---|---|
| Status | production (12/10) |
| Language | C++17 |
| Builds | `oca_keys_lib` (linked into every program through oca_apis), `oca_keys` -> cpp/bin/oca_keys, `oca_keys_test` |
| Runs from | by hand: `cpp/bin/oca_keys init|list|set NAME|rm NAME|check|info|path|source|exec|kms|smartcard add` |
| Reads | `~/.config/oca/keys/oca_keys.ehd` (`OCA_KEYS_DB`), `oca_keys_unlock.json` beside it, through `epdb_auth_tool` |
| Writes | the same (only `oca_keys` writes) |
| Development version | oca_public python/oca_keys |

## Files

| File | What it is |
|---|---|
| key_source.h | `secret(NAME)`: the environment first, else the store (opened once a process: OCA_KEYS_KEY_FILE / _RSA / _SMARTCARD, the saved KMS settings, or the password at a terminal); trading key names refused; `live_key(NAME)` for the broker code only; the record names (`record_for`) |
| key_source.cpp | its code |
| keystore.h | the EPDB database through `epdb_auth_tool` (password, key file, RSA key, smart card); secrets on its standard input only |
| keystore.cpp | its code |
| unlock.h | the database password from AWS KMS, Google Cloud KMS, Azure Key Vault, HashiCorp Vault or a command, through their own CLIs; base64; the settings file |
| unlock.cpp | its code |
| sysutil.h | the POSIX layer: run a program with no shell (input, outputs, a time limit), find it on the PATH, private folders and files, a password with no echo, wipe |
| sysutil.cpp | its code |
| keys_cmd.h | the `oca_keys` command's interface and usage |
| oca_keys.cpp | the `oca_keys` command (also takes `oca_keys keys ...`, the shared CLI test's form) |
| keys_test.cpp | the store on scratch EPDB databases (made-up values; skipped without epdb_auth_tool), the unlock settings, the key source |
| test_main.h | the tiny test runner keys_test.cpp uses |

## Tests

`cpp/bin/oca_keys_test`, and `automate/tests/run_oca_keys_cli_tests.sh` (`oca_keys` end to end; the made-up cloud
CLIs in `automate/tests/keys_fakes/`). oca_public's `automate/tests/run_oca_keys_tests.sh` runs the same CLI test
on the Python twin. Every test sets `OCA_KEYS_DB` to a scratch path: never the person's own store.
