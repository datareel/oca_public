# oca_public: AI-assisted work with the OCA public source

This file is for AI-assisted work with oca_public, the public source of OCA (Open Crypto Analysis): the Python
development version (`python/`) and, in `oca_prod/`, the cleaned copy of the C++17 production source. It tells an
AI agent (Claude Code, Gemini CLI, GitHub Copilot, Codex and others) how to assist a person to build, set up,
connect and test OCA. The agent assists; a person approves every step. `CLAUDE.md` and `GEMINI.md` only import this
file; [llms.txt](llms.txt) is the index and [llms-full.txt](llms-full.txt) holds everything in one file.

**For the C++ programs (the models, traders, process managers, windows) the rules and guides are
[oca_prod/AGENTS.md](oca_prod/AGENTS.md) and [oca_prod/docs/ai/](oca_prod/docs/ai/README.md):** building, setting
up a node, connecting market data, news and keys, the AI agent cores, tests and upgrades, troubleshooting. Run them
from inside `oca_prod/`. Every rule there applies here.

Why two versions: the Python one needs no compiling and is for development; the C++ one is for production (less CPU
and memory on cloud servers, faster for live trading). See [docs/DEVELOPMENT_MODEL.md](docs/DEVELOPMENT_MODEL.md).

Every trader in this repository is **virtual**: simulated fills on Coinbase market data, no orders. Research from
public market data, not financial advice ([NOTICE](NOTICE)).

## 0. Before you use AI assistance

Review your organization's AI usage policies and get approval before you use AI assistance with OCA, and use only
approved AI models. **For the agent:** ask the person to confirm that at the start of a session. Naming an AI tool
here is a reference only, not an endorsement.

## 1. Rules (short form; oca_prod/AGENTS.md section 1 is the full list)

1. A person approves every step that changes something; read-only checks may run without asking.
2. Never print, log, commit or send a key (`COINGECKO_API_KEY`, `CRYPTOPANIC_API_KEY`, `CRYPTOCOMPARE_API_KEY`,
   `ANTHROPIC_API_KEY`, `GEMINI_API_KEY`, any `key_env`). Keys come only from the environment (the node's secrets
   database, `automate/drsecrets.sh`) or OCA's encrypted key store (`python3 -m oca_keys`, the twin of oca_prod's
   `oca_keys`; an EPDB database, the default; [oca_prod/docs/keys.md](oca_prod/docs/keys.md)). No plain key file.
   **An agent never reads a key value**, even when the person asks; the person types it at the hidden prompt
   (`python3 -m oca_keys set NAME`). `python3 -m oca_keys source` tells where each key comes from, never a value.
   **Live trading:** this Python development version trades virtual only. Live trading on the user's own Coinbase
   account is in the C++ production version (`oca_prod/`), off by default behind the live switch, the limits, a
   per-minute throttle and the kill switch: see `oca_prod/docs/LIVE_TRADING.md`. No order of any kind at Coinbase
   without the person's own words for it. The end user can make any necessary change on their end, with the
   appropriate warnings (that file, section 5): in their own copy, never in the shipped code, warning first.
3. Jobs run on a development core (`automate/oca_run.sh --core dev ...`): `oca_run.sh` refuses the main data root.
   Tests use a scratch `OCA_DATA` (`automate/tests/run_tests.sh` makes one); never point a test at real data.
4. Trading decisions (limits, models, a core's AI backend, promoting or stopping a core) are the person's. This
   repository trades virtually only.
5. `oca_prod/` is a copy of the production source, refreshed by a script, not edited by hand. A change to the C++
   goes to the production source first.
6. Paths only in `bash/env/set_vars.sh` and `python/oca_common/paths.py`; no host names, IPs or home paths in code.

## 2. What is where

| Path | What it is |
|---|---|
| `python/` | the Python development version: one package per model or service, each a twin of an oca_prod C++ part ([python/README.md](python/README.md)) |
| `automate/` | the job runner `oca_run.sh`, the process managers, the Tk windows' launchers, keys, the release tools, `tests/` ([automate/README.md](automate/README.md)) |
| `bash/env/set_vars.sh` | the environment: the only place paths are set |
| `oca_prod/` | the cleaned copy of the production C++ source ([oca_prod/README.md](oca_prod/README.md), [oca_prod/AGENTS.md](oca_prod/AGENTS.md)) |
| `docs/` | the documentation ([docs/README.md](docs/README.md)), including [docs/RELEASING.md](docs/RELEASING.md) |

## 3. The Python version

Python 3.12 with pandas, numpy and Tk, and the DataReel 7.5.2 Python wheel for the databases
(`datareel-7.5.2-cp312-cp312-linux_x86_64.whl`, see [python/oca_db/README.md](python/oca_db/README.md)). No install
step: the scripts set `PYTHONPATH` to `python/`.

    python3 -m pip install --user pandas numpy
    python3 -m pip install --user --no-index datareel-7.5.2-cp312-cp312-linux_x86_64.whl
    mkdir -p ~/oca_data                                    # the data root (OCA_DATA); empty is fine
    . bash/env/set_vars.sh
    (cd python && python3 -m oca_cores.registry init dev)  # a development core: ~/oca_data/cores/dev
    automate/oca_run.sh --core dev market_follow           # Coinbase / Kraken / CoinGecko public data, no key
    automate/oca_run.sh --core dev cip                     # one CIP run: cores/dev/screeners/cip/
    automate/oca_launcher.sh                               # the Tk windows (--check needs no display)

`automate/oca_run.sh` with no job lists every job. `automate/oca_public_dev.crontab` is the schedule block for a
development node (show it to the person before adding it). Data connections and keys work as in the C++ version
([oca_prod/docs/ai/data-connections.md](oca_prod/docs/ai/data-connections.md)); the AI agent cores too
([oca_prod/docs/ai/ai-traders.md](oca_prod/docs/ai/ai-traders.md); the prompts in `python/oca_cores/prompts/` are
generic examples: write your own policy).

## 4. Tests and parity

    automate/tests/run_tests.sh                    # every Python suite and shell test on a scratch OCA_DATA, then readme_check
    automate/tests/run_tests.sh oca_cip            # one package

The parity tests that hold the Python and the C++ to the same output, byte for byte, are in
`oca_prod/automate/tests/` (`*_parity.py --public <this repo>/python`) and need a C++ build
([oca_prod/docs/ai/testing-and-upgrades.md](oca_prod/docs/ai/testing-and-upgrades.md)). Each must report 0 differences.

## 5. Changing the code

- A model changes here first, with its test; it moves to C++ when its parity test shows 0 differences. Keep package
  names, settings keys, file formats and object classes the same on both sides.
- New files carry the GPL header with `SPDX-License-Identifier: GPL-3.0-or-later`; every folder's README.md lists
  its files (`automate/readme_check.sh`); `python3 automate/oca_llms_full.py` after editing this file or llms.txt.
- Never commit keys, tokens, account ids, vendor data or binaries. Before anything is published:
  `automate/public_release_check.sh` (no private names, keys or binaries anywhere in the tree).
- Git: work on a branch, stage explicit paths; no model names or Co-Authored-By lines in commit messages.
- Database replication stays off in this repository (production replicates through oca_prod's oca_repl_hub).

## 6. Getting help

Gather the version (`version.txt`), the OS, the exact command and its output with keys removed, and what was
expected; the person decides whether to open an issue. OCA sends nothing anywhere on its own.
