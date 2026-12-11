# oca_prod

<img src="docs/images/oca_icon/oca-icon.svg" alt="OCA" width="96" height="96">

OCA (Open Crypto Analysis) production: the finished, tested C++ programs the OCA crypto models run from.
Development happens in oca_public (Python); a part comes here only once it is ported to C++ and
parity-tested against the Python. The models: CIP (Coins In Play, the crypto version of OSA's SIP), TAM and FAM, each
with configurable model cores. Traders: virtual, paper and live, on Coinbase only (spot long, shorts through Coinbase
futures). Every database is a DataReel 7.5.2 object database with B-tree and vector indexes; replicated to the standby by
oca_repl_hub (gxObjRepl through the DRLB 2.2 MUX on port 2073, one cloud server for OSA and OCA).

| | |
|---|---|
| Status | production |
| Language | C++17 (Python only where an API exists only in Python: none so far) |
| Builds | `cmake -S cpp -B cpp/build && cmake --build cpp/build -j4` -> `cpp/bin/` |
| Runs from | the primary (the workstation, primary-host); the backup (the the backup provider backup-host, ssh alias `backup`) is the standby since 12/01/2026 |
| Reads / Writes | `$OCA_DATA` (default `~/oca_data`), set only in bash/env/set_vars.sh |
| Remote | `git-server` = `git@git-server:oca/oca_prod` (the git host), branch `master` (never GitHub) |
| AI agents | [AGENTS.md](AGENTS.md) and [docs/ai/](docs/ai/README.md): building, setup, data connections, AI cores, tests, troubleshooting ([llms.txt](llms.txt)) |
| Plan | claude_code_docs `OCA_PROD_PLAN_20261118.md` (names shared with `OCA_PUBLIC_PLAN_20261118.md`) |


## Why a Python version and a C++ version

OCA is written twice, on purpose. The **Python version** (oca_public) needs no compiling: edit a file and run it.
It is the development version, for trying new models, rules, risk limits and AI prompts on a development core, for
research and backtests, and as the plain reference of what each model does. The **C++ version** (oca_prod) is the
production version: compiled C++17 on DataReel 7.5.2, it starts fast and uses far less CPU and memory (one live CIP
run: 0.6 s of CPU and 29 MB in C++, 8.6 s and 88 MB in Python), so it suits cloud servers that run 24/7, runs more
strategy cores on a smaller server, and is the faster, steadier choice for live trading. Both write the same files,
and parity tests hold them to the same results byte for byte; new work starts in Python and is ported to C++ once it
has proven itself. The full explanation: [docs/DEVELOPMENT_MODEL.md](docs/DEVELOPMENT_MODEL.md).

## Files

| File | What it is for |
|---|---|
| .gitignore | build output, binaries in cpp/bin, Python caches, API key files |
| .readme_skip | vendored trees that `automate/readme_check.sh` does not look inside |
| AGENTS.md | the guide for AI-assisted work: rules, what is where, the shortest path, read-only checks (docs/ai/ has the task guides) |
| CLAUDE.md | imports AGENTS.md for Claude Code (plus this repo's private rules) |
| GEMINI.md | imports AGENTS.md for Gemini CLI |
| COPYING.LESSER | the GNU LGPL v3 text, for the vendored DataReel 7.5.2 (cpp/3plibs/datareel) |
| LICENSE | the GNU General Public License version 3 text: OCA is GPL v3 or later |
| NOTICE | the copyright, the GPL grant and its section 7 additional terms (not financial advice, keep the notices, mark modified versions, names and logos); shown by every OCA window's Help > Legal Notices |
| llms.txt | the index of the AI agent guides (llmstxt.org format) |
| llms-full.txt | AGENTS.md and every docs/ai guide in one file, made by automate/oca_llms_full.py |
| THIRD_PARTY_NOTICES.txt | every bundled or linked component and its license |
| version.txt | the oca_prod version |

## Directories

| Directory | What it is for |
|---|---|
| automate/ | the scripts cron and the operator run (each with its README row) |
| bash/ | shell environment scripts |
| bin/ | reserved by the initial setup (empty) |
| cpp/ | the C++ programs, their build, and the vendored libraries |
| data/ | reviewed reference data the programs read |
| docs/ | documents that are not one directory's README, starting with the README format |
| python/ | API bridges, only where an API exists only in Python (empty) |

## Build and test

    source bash/env/set_vars.sh
    cmake -S cpp -B cpp/build -DCMAKE_BUILD_TYPE=Release
    nice -n 10 cmake --build cpp/build -j4
    cpp/bin/oca_selftest
    automate/readme_check.sh

## License

Copyright (C) 2022-2026 DataReel Software Development. OCA is free software under the GNU General Public License version
3 or (at your option) any later version ([LICENSE](LICENSE)), with the additional terms in [NOTICE](NOTICE): not
financial advice, keep the notices, mark modified versions, and no rights to the names and logos. DataReel 7.5.2 is LGPL v3 or later
([COPYING.LESSER](COPYING.LESSER)); the other components are listed in [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
Each source file carries the GPL header with `SPDX-License-Identifier: GPL-3.0-or-later` (vendored `3plibs/` files keep
their own). Every OCA window has Help > Legal Notices (NOTICE) and Help > About OCA.

Only the source code in the official ocacore source distribution is open source under the GPL. Provider data, model
core rules and settings, derived algorithmic code that is not in the distribution, database content, reports and
keys are not part of it and stay private to DataReel Software Development; the data, rules and trading methods any
other user or entity creates with the code stay private to them (see "Scope of this license" in [NOTICE](NOTICE)).

OCA is released as source code only: no binaries are distributed (owner 12/09). The programs are built from source on
each node's own build host.
