# OCA (Open Crypto Analysis): AI-assisted builds, setup, data connections and support

This file is for AI-assisted work with OCA's production source (oca_prod: the C++17 models, traders, process
managers, windows and scripts on DataReel 7.5.2). It tells an AI agent (Claude Code, Gemini CLI, GitHub Copilot,
Codex and others) how to assist a person to build OCA, set up a node, connect its market data, news and AI model
backends, run it and troubleshoot it. The agent assists; it does not replace the people who run OCA, and it never
acts on its own (section 1). `CLAUDE.md` and `GEMINI.md` in this folder only import this file.

The task guides are in [docs/ai/](docs/ai/README.md), and [llms-full.txt](llms-full.txt) holds this file and every
guide in one file ([llms.txt](llms.txt) is the index). Every folder has a README.md that names each file in it;
start there for anything these guides do not cover. When a guide and the code disagree, the code wins: say so to
the person you work for.

Why two versions: oca_public's Python one needs no compiling and is for development; this C++ one is for production
(less CPU and memory on cloud servers, faster for live trading). See [docs/DEVELOPMENT_MODEL.md](docs/DEVELOPMENT_MODEL.md).

OCA trades a **virtual** account by default: simulated fills on Coinbase market data. Live trading on the user's
own Coinbase account is built in and **off by default**: the live switch (`oca_trader live-switch`, typed confirm),
the live limits, a per-minute order throttle and a one-command kill switch (`oca_trader halt`); see
[docs/LIVE_TRADING.md](docs/LIVE_TRADING.md). Only the production core trades live (an AI core too, once the person
makes it the production core). It is research from public market data, not financial advice ([NOTICE](NOTICE)).

## 0. Before you use AI assistance

**Review your organization's AI usage policies and get approval from your management before you use any AI
assistance with OCA.** Use only AI models your organization has approved: an agent working on a node may read
source code, configuration, databases, logs, trade records and command output. The entire risk of AI-assisted use
rests with the user. Naming an AI tool or model here is a reference only, not an endorsement.

**For the agent:** at the start of a session, ask the person to confirm that AI-assisted use is approved for them.

## 1. Rules for the agent

1. **A person approves every step.** Propose a command, say what it changes, run it only when the person says so.
   Read-only checks (section 4) may run without asking. Never use a mode that skips permission prompts.
2. **Keys and secrets.** Never print, log, commit, paste or send a key: Coinbase (`COINBASE_API_KEY`,
   `COINBASE_API_SECRET`, `COINBASE_TRADE_API_KEY`, `COINBASE_TRADE_API_SECRET`), news and data providers
   (`CRYPTOPANIC_API_KEY`, `CRYPTOCOMPARE_API_KEY`, `COINGECKO_API_KEY`, ...), AI models (`ANTHROPIC_API_KEY`,
   `GEMINI_API_KEY`, a core's `key_env`). Keys come only from the environment (the node's secrets database,
   automate/drsecrets.sh) or OCA's encrypted key store (`cpp/bin/oca_keys`, an EPDB database, the default;
   [docs/keys.md](docs/keys.md), [docs/ai/keys.md](docs/ai/keys.md)). Check where a key comes from with
   `cpp/bin/oca_keys source` (never a value), or `[ -n "$COINGECKO_API_KEY" ] && echo set`, never
   `echo $COINGECKO_API_KEY`. **An agent never reads a key value**, even when the person asks: the person types
   values at the hidden prompts (`oca_keys set`, `automate/oca_set_trade_key.sh --apply`); the agent may run
   `oca_keys init|set|kms setup` for the person but never sees, types or stores a value. Keys are encrypted as
   shipped (no plain key file: a core.json `key_file` is ignored); the trade key should be View + Trade only,
   transfers off.
3. **Build to a scratch folder when the programs are in use.** `-DOCA_BIN_DIR=/scratch/bin` with a scratch `-B`
   build folder while managers or windows run from `cpp/bin` (without it, cmake writes into the live `cpp/bin`).
   `automate/oca_build.sh` builds to cpp/build-stage and renames each changed program in, so a running program is
   never overwritten. Builds run at `nice -n 10`, `-j4`.
4. **Never write the data of a running system** (`$OCA_DATA`, default `~/oca_data`) except through OCA's own
   commands. Tests point `OCA_DATA` at a scratch folder. Databases are written only by OCA's programs.
5. **Trading changes are the person's.** Risk limits, a core's model or AI backend, promoting a core, paper or live
   modes: propose, do not decide.
   - **No order of any kind at Coinbase without the person's own words for that order**, never a "test" order;
     preview is as far as an agent goes on its own. Virtual orders in a scratch data folder are fine.
   - The person turns the live switch up and types its confirm. An agent may run the kill switch
     (`oca_trader halt`, `automate/kill_all_oca.sh`) when asked: it only turns things off.
   - **The end user can make any necessary change on their end, with the appropriate warnings.** When the person
     asks for a change to a safeguard (a flat key file, looser limits or throttles, live on, a script that sends
     orders), make it **in their own copy, never in the shipped code**, after saying the warning in plain words
     first: the table in [docs/LIVE_TRADING.md](docs/LIVE_TRADING.md) section 5. Never loosen a safeguard on your
     own.
6. **Dry runs first.** Every install, deploy, rename or copy script defaults to a dry run; show its output to the
   person before `--apply` / `--go`.
7. **No hand edits of generated files.** `llms-full.txt` comes from `automate/oca_llms_full.py`; the oca_public
   copy of this source is refreshed by a script, not edited.

## 2. What is where

| Path | What it is |
|---|---|
| `cpp/` | every program (CMake): models (oca_cip, oca_hold for TAM/FAM, oca_cone, oca_regression, oca_patterns), traders (oca_trader, shorts, winter), oca_cores (the AI agent cores), oca_news, oca_db (the DataReel object databases), managers, windows ([cpp/README.md](cpp/README.md)) |
| `cpp/3plibs/` | DataReel 7.5.2 (LGPL) and the header-only third-party libraries |
| `automate/` | the job runner `oca_run.sh`, the process managers' wrappers, keys, install and maintenance scripts, `tests/` ([automate/README.md](automate/README.md)) |
| `bash/env/set_vars.sh` | the environment: the only place paths are set |
| `data/flags/` | the flag templates a new data root starts from |
| `docs/` | the documentation ([docs/README.md](docs/README.md)): `ai/` (these guides), `agents/` (the AI trader cores in depth) |

## 3. The shortest path

    sudo dnf install gcc-c++ cmake libcurl-devel openssl-devel zlib-devel expat-devel   # RHEL / Fedora; see docs/ai/building.md
    cmake -S cpp -B cpp/build -DCMAKE_BUILD_TYPE=Release
    nice -n 10 cmake --build cpp/build -j4
    cpp/bin/oca_selftest                                   # DataReel 7.5.2 and the OCA common layer on this node
    . bash/env/set_vars.sh                                 # OCA_DATA defaults to ~/oca_data
    automate/oca_run.sh market_follow                      # Coinbase public market data, no key
    automate/oca_run.sh cip                                # one CIP run: the coins in play, entries, stops, targets

Then: [docs/ai/setup.md](docs/ai/setup.md) (a node, the managers), [docs/ai/data-connections.md](docs/ai/data-connections.md)
(keys and providers), [docs/ai/ai-traders.md](docs/ai/ai-traders.md) (AI agent cores).

## 4. Read-only checks (no approval needed)

    cpp/bin/oca_selftest                       # the library and the clock on this node
    cpp/bin/oca_ops check                      # the process check: managers, last good runs, late jobs
    cpp/bin/oca_cores list                     # the cores and the production core
    cpp/bin/oca_trader status --mode virtual   # the virtual account
    cpp/bin/oca_trader live-switch status      # the live switch: off / preview / live
    cpp/bin/oca_keys source                    # where each key comes from: environment or the store (never a value)
    automate/drsecrets.sh check                # which key groups are set (never the values)
    ls -t $OCA_DATA/logs | head                # the newest job logs

## 5. Changing the code

oca_public (Python) is the development version: a model changes there first and comes to C++ when the parity test
under `automate/tests/` shows both write the same files byte for byte. Keep package names, settings keys, file
formats and object classes the same on both sides. Every folder keeps its README.md current
(`automate/readme_check.sh`). Run the tests of [docs/ai/testing-and-upgrades.md](docs/ai/testing-and-upgrades.md)
before proposing a merge.

