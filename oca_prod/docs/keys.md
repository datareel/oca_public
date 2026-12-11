# Keys: OCA's encrypted key store

OCA needs no key for its market data (Coinbase's public API) or the virtual account. A key is needed only for the
optional news and data providers (CryptoPanic, CryptoCompare, CoinGecko, CoinMarketCap), an AI trader core that
calls a paid model, and live trading on your own Coinbase account.

**Every key is encrypted as shipped.** OCA reads no plain text key file. Its data, news and model key lookup refuses
a name that marks a trading key (`LIVE`, `TRADE`, `TRADING`, `BROKER`); only the broker code reads the Coinbase
trade key, and whether an order is sent is the live switch's, the live limits', the throttle's and the kill
switch's ([LIVE_TRADING.md](LIVE_TRADING.md)). The end user can change their own copy, with the appropriate
warnings first; an AI agent never reads a key value, even when asked ([../AGENTS.md](../AGENTS.md), section 1;
[LIVE_TRADING.md](LIVE_TRADING.md) section 5). No telemetry: OCA sends nothing about you or your keys anywhere.

## Where a key comes from

OCA looks for each key in this order, and keeps it in memory only:

1. **The environment.** A secrets loader your node already runs puts it there (for example `drsecrets.sh`), or you
   type it into the shell that starts OCA with `read -rs`.
2. **OCA's encrypted key store** (the default for a new install): an **Encrypted Password Database (EPDB)** file
   that `oca_keys` manages, `~/.config/oca/keys/oca_keys.ehd`.

| Environment variable | Store record and field |
|---|---|
| `COINBASE_API_KEY` | `coinbase`, username (the view key's name, `organizations/.../apiKeys/...`) |
| `COINBASE_API_SECRET` | `coinbase`, password (the view key's private key) |
| `COINBASE_TRADE_API_KEY` | `coinbase-trade`, username (the trade key's name; read by the broker code only) |
| `COINBASE_TRADE_API_SECRET` | `coinbase-trade`, password (the trade key's private key) |
| `CRYPTOPANIC_API_KEY`, `CRYPTOCOMPARE_API_KEY`, `COINGECKO_API_KEY`, `COINMARKETCAP_API_KEY` | `cryptopanic`, `cryptocompare`, `coingecko`, `coinmarketcap`, password |
| `ANTHROPIC_API_KEY` | `anthropic`, password |
| any other `key_env` of a core, `NAME` | `NAME` in lower case without `_API_KEY`, `_KEY` or `_TOKEN` (`GEMINI_API_KEY` is `gemini`), password |

`oca_keys source [VAR...]` tells where each key comes from, never its value:

```console
$ oca_keys source COINBASE_TRADE_API_KEY COINGECKO_API_KEY ANTHROPIC_API_KEY
COINBASE_TRADE_API_KEY  set (the keys database: coinbase-trade username)
COINGECKO_API_KEY  set (the environment)
ANTHROPIC_API_KEY  missing: no key: ANTHROPIC_API_KEY is not set (keys come only from the environment or OCA's encrypted keys database: no anthropic password there; oca_keys set anthropic)
```

## What you need

`oca_keys` opens the database through EPDB's `epdb_auth_tool`, which OCA does not include. Install the EPDB package
first (free, no additional cost; it runs on your computer with no cloud key service). When `epdb_auth_tool` is not
on the `PATH`, give `--epdb-auth-tool PATH` (or set `OCA_EPDB_AUTH_TOOL`). Without EPDB, everything that needs no
key still works, and keys can still come from the environment.

## The database

| | |
|---|---|
| File | `~/.config/oca/keys/oca_keys.ehd` (the `keys` folder mode 700) |
| Another file | `--keys-db FILE`, or `OCA_KEYS_DB=FILE` (a path, never a key) |
| Never | inside `$OCA_DATA`: the data folder is copied to standby nodes |
| Records | one a key, by name (`coinbase`, `coinbase-trade`, `coingecko`, `anthropic`, ...): letters, digits, `_ - . /`, up to 64 |
| Fields | `username` (the API key id), `password` (the secret), `account-information`, `website-link`, `notes` |

## Unlocking it

**The default is the database password, typed at a terminal: EPDB on your computer, with no other service.** The
other methods are optional and used only when you set them up. Give at most one option.

| Option on `oca_keys` | Unlocks with |
|---|---|
| (none) | the database password, asked with no echo (8 characters or more); with no terminal, the first line of standard input |
| `--key-file FILE` | an EPDB key file (`oca_keys init --key-file FILE` makes it when it is missing) |
| `--rsa-key [--rsa-passphrase-file FILE]` | your EPDB RSA key |
| `--smartcard [--smartcard-slot N] [--smartcard-cert-id ID] [--smartcard-provider MODULE]` | a smart card or token with PKCS#11 that has access to the database (`oca_keys smartcard add`); the PIN asked with no echo |
| `--unlock-command "PROGRAM ARGS"` | the first line a command prints (a password manager's command line, a script) |
| (saved) `oca_keys kms setup` | the password kept in AWS KMS, Google Cloud KMS, Azure Key Vault or HashiCorp Vault, read through that service's own command line tool (below); `--no-kms` asks for the password instead |

The password, the PIN and every value reach `epdb_auth_tool` on its standard input, never on its command line, so
they do not show in a process list.

### The jobs, the managers and the trader

OCA's programs (`oca_trader`, `oca_news_fetch`, `oca_regime`, `oca_cores`, ...) open the store once, when they
first need a key that is not in the environment, and unlock it with the first of these that is set:

| Setting (environment; for the managers, in the shell or unit that starts them) | Unlocks with |
|---|---|
| `OCA_KEYS_KEY_FILE=FILE` | an EPDB key file |
| `OCA_KEYS_RSA=1` (`OCA_KEYS_RSA_PASSPHRASE_FILE=FILE`) | your EPDB RSA key |
| `OCA_KEYS_SMARTCARD=1` (`_SLOT`, `_CERT_ID`, `_PROVIDER`) | a smart card; the PIN at a terminal only |
| (saved) `oca_keys kms setup` | the KMS, vault or command |
| (none of these) | nothing: a job never prompts, so the key is missing and the job goes on without it |

The managers and their jobs run with no terminal, so they need a key file, an RSA key or the KMS / vault / command
unlock. **For an unattended node, the KMS / vault / command unlock keeps no secret on the node's disk**; a key file
is a secret on disk, readable by you alone. There is no password file: OCA keeps no password in a plain file.

A node that already runs the secrets database script (`automate/drsecrets.sh`, loaded by `automate/oca_keys.sh`)
keeps working unchanged: those keys are in the environment, which comes first.

### A smart card

EPDB can open the database with a smart card or USB token (PKCS#11: a PIV card, a YubiKey-type token, an HSM with a
PKCS#11 module). Give the card access once, unlocking with the password, then use it:

```console
$ oca_keys smartcard add --smartcard-cert-id 01
keys database password:
the smart card has access to /home/you/.config/oca/keys/oca_keys.ehd (unlock with: oca_keys --smartcard list)

$ oca_keys --smartcard list
smart card PIN:
coinbase
```

A new database is always made with a password (or `--key-file`); add the card after.

### A KMS, a vault or a command (optional)

With `oca_keys kms setup` the database's **password** is kept by a key service you already use, and OCA asks that
service for it instead of asking you. OCA builds in no cloud library and sends nothing itself: it runs the
service's own command line tool, which you install and sign in to first. The keys stay in the EPDB file either way.

| Provider | Tool | Setup | The password is kept |
|---|---|---|---|
| `aws` | AWS CLI (`aws`) | `--key-id ID\|ARN\|alias/NAME [--region R] [--profile P]` | encrypted by your KMS key; the ciphertext (useless without the key) in the settings |
| `gcp` | Google Cloud CLI (`gcloud`) | `--key projects/P/locations/L/keyRings/R/cryptoKeys/K` | encrypted by your Cloud KMS key, as aws |
| `azure` | Azure CLI (`az`) | `--vault NAME --secret NAME` | as a Key Vault secret |
| `vault` | HashiCorp Vault CLI (`vault`) | `--kv-path PATH [--field password]` (`VAULT_ADDR`, `VAULT_TOKEN` as the tool reads them) | in a KV secret |
| `command` | any program | `--unlock-command "PROGRAM ARGS"` | where that program keeps it (OCA stores nothing) |

```console
$ oca_keys kms setup --provider aws --key-id alias/oca-keys --region us-east-1
keys database password:
the keys database's password now comes from aws (/home/you/.config/oca/keys/oca_keys_unlock.json)
oca_keys and every command that reads a key unlock through it; --no-kms asks for the password instead

$ oca_keys kms test
aws unlocked /home/you/.config/oca/keys/oca_keys.ehd (2 keys)
```

`setup` first checks the password you type opens the database, stores it with the provider, reads it back and
compares, and only then saves `oca_keys_unlock.json` beside the database (mode 600, no secret in it). The password
never goes in a tool's arguments: `gcloud` and `vault` get it on standard input; `aws` and `az` read it from a
temporary file in the private keys folder, mode 600, which is zeroed and removed at once. `--tool PATH` names the
tool when it is not on the `PATH`.

| Command | What it does |
|---|---|
| `oca_keys kms setup --provider P ...` | store the password with P and save the settings |
| `oca_keys kms status` | the provider and its settings (no secret), and whether its tool is found |
| `oca_keys kms test` | unlock through the provider and count the keys |
| `oca_keys kms remove [--yes]` | remove the settings (the password is asked again); an Azure or Vault secret stays there until you remove it |
| `oca_keys kms providers` | the providers and their options |

Any service charges and sign-ins are the provider's.

## The commands

| Command | What it does |
|---|---|
| `oca_keys init` | make the database (asks for the password twice) |
| `oca_keys set NAME [--fields username,password,...]` | add a key or change its fields: each field asked with no echo; an empty answer keeps the field |
| `oca_keys list` | the key names (`oca_keys` alone does the same) |
| `oca_keys check [NAME...]` | each key and whether its username and password are set (never the values); exit 3 when one is missing |
| `oca_keys rm NAME [--yes]` | remove a key, after a `[y/N]` confirmation |
| `oca_keys info` | the database's EPDB format, key count, RSA / smart card users and key generation |
| `oca_keys path` | the database's path (no unlock) |
| `oca_keys source [VAR...]` | where each key comes from: the environment, the database, or why it is missing (never a value) |

### First setup

```console
$ oca_keys init
the new keys database's password:
the same password again:
made the keys database /home/you/.config/oca/keys/oca_keys.ehd

$ oca_keys set coingecko --fields password
keys database password:
coingecko API secret (password): <paste the key>
saved coingecko (password)

$ oca_keys set coinbase-trade
keys database password:
coinbase-trade API key id (username): <paste the key name>
coinbase-trade API secret (password): <paste the private key>
saved coinbase-trade (username, password)
```

Nothing you paste is shown. A private key in PEM lines is pasted on one line with `\n` between its lines (OCA turns
them back into line breaks); an Ed25519 key is one line already. Make the trade key **View + Trade only, with
transfers and withdrawals off**; having it stored sends no order (the live switch is off until you turn it up). With
no terminal, `oca_keys set` reads `field=value` lines on standard input after the password line (a script that
already holds them in memory).

The Python development version has the same commands: `python3 -m oca_keys ...` (oca_public `python/`).
