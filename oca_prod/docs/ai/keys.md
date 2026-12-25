# Keys: setting up OCA's encrypted key store

Rules first ([../../AGENTS.md](../../AGENTS.md), section 1): the person types every key value at a hidden prompt;
the agent never sees, types, prints or stores one, even when asked. As shipped there is no plain text key file; a
change to that on the person's end comes with a warning first ([../LIVE_TRADING.md](../LIVE_TRADING.md) section 5).
The full reference is [../keys.md](../keys.md).

## 1. Is a key needed?

Not for Coinbase market data or the virtual account. Only for the optional news and data providers (CryptoPanic,
CryptoCompare, CoinGecko, CoinMarketCap), an AI core on a paid model (`api` backend, a `command` backend with
`auth: api_key`) and live trading (the Coinbase trade key). Check first (read only; never shows a value):

    cpp/bin/oca_keys source                                 # every key OCA reads
    cpp/bin/oca_keys source GEMINI_API_KEY                  # a core's key_env

A key already in the environment (the node's secrets database script, `automate/oca_keys.sh` / `drsecrets.sh`) wins
and needs nothing here.

## 2. The default: EPDB with a password

Needs EPDB's `epdb_auth_tool` (`command -v epdb_auth_tool`; install the EPDB package if it is missing, free, no
cloud service). Each command asks the person for the database password with no echo:

    cpp/bin/oca_keys init                                   # the person sets the password (twice, 8+ characters)
    cpp/bin/oca_keys set coingecko --fields password        # the person pastes the key
    cpp/bin/oca_keys set anthropic --fields password        # an AI model key, only when a core needs it
    cpp/bin/oca_keys check coingecko                        # "coingecko  username empty password set"

The trade key (`oca_keys set coinbase-trade`: its name, then its private key) is the person's to add, View + Trade
only with transfers off; storing it sends no order ([../LIVE_TRADING.md](../LIVE_TRADING.md)). The database is
`~/.config/oca/keys/oca_keys.ehd`, folder mode 700, never in `$OCA_DATA`.

## 3. Unattended: the process managers and their jobs

They run with no terminal, so the person picks an unlock method that needs none and sets it (a path or `1`, never a
key) in `$OCA_DATA/etc/oca.env`; the next job uses it, with no restart ([../NO_RESTART.md](../NO_RESTART.md)).

| Choice | Steps | Secret on the node's disk |
|---|---|---|
| KMS or vault (recommended for a server) | the person installs and signs in to the provider's tool, then `cpp/bin/oca_keys kms setup --provider aws --key-id alias/NAME [--region R]` (or `gcp --key projects/...`, `azure --vault V --secret S`, `vault --kv-path PATH`) and types the database password; `cpp/bin/oca_keys kms test` | none (the cloud identity unlocks it) |
| A password manager | `cpp/bin/oca_keys kms setup --provider command --unlock-command "pass show oca/keys"` | the manager's own |
| An EPDB RSA key | `OCA_KEYS_RSA=1` (and `OCA_KEYS_RSA_PASSPHRASE_FILE`) | the RSA key |
| An EPDB key file | `cpp/bin/oca_keys init --key-file FILE` on a new database; `OCA_KEYS_KEY_FILE=FILE` | the key file (mode 600) |

A smart card (`oca_keys smartcard add`, then `--smartcard` / `OCA_KEYS_SMARTCARD=1`) needs a person for the PIN, so
it suits work at a terminal, not the managers.

Check it as a manager would, with no terminal:

    cpp/bin/oca_keys source </dev/null

## 4. When it fails

| Message | Meaning |
|---|---|
| `epdb_auth_tool not found` | EPDB is not installed, or give `--epdb-auth-tool PATH` / `OCA_EPDB_AUTH_TOOL` |
| `no keys database at ...` | `oca_keys init` not run yet, or `OCA_KEYS_DB` points elsewhere |
| `... is locked: no unlock method` | no terminal and none of the section 3 settings: pick one |
| `... (the database stays locked)` | the wrong password, key file or card |
| `aws unlock: aws failed ...` (or gcp, azure, vault, command) | the provider's tool: not signed in, no access to the key; `--no-kms` uses the password |
| `names a live trading key` | refused by design: only the broker code reads the trade key; `oca_keys exec` never hands it to a program |
| `no API key: set NAME, or store it: oca_keys set ...` | an AI core's key is in neither place; a core.json `key_file` is ignored (no plain key file) |
