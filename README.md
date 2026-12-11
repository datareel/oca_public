# oca_public

<img src="docs/images/oca_icon/oca-icon.svg" alt="OCA" width="96" height="96">

Open Crypto Analysis (OCA): crypto market analysis models (CIP intraday picks, TAM swing and FAM long hold lists,
forecast cones, regime, patterns, news) and virtual traders that test them, on Coinbase market data. This repo is
the Python development version; `oca_prod/` holds the C++ production version, which uses the same package names,
settings keys and output files, so the two are compared byte for byte by parity tests. A part moves to C++ once it is
ported and parity tested. The live research results are on https://ocacore.com/crypto/.

| | |
|---|---|
| Status | production (oca_prod) / development (this repo); released as source code only |
| Language | Python 3.12 (pandas, numpy, Tk; the DataReel 7.5.2 `datareel` module for the databases), bash; C++17 in `oca_prod/` |
| Runs from | automate/oca_run.sh and the process managers (automate/oca_public_dev.crontab has ensure lines only) |
| Reads / Writes | `$OCA_DATA` (default `~/oca_data`), set only in `bash/env/set_vars.sh` |
| Production version | `oca_prod/` (C++, DataReel 7.5.2) |
| AI agents | [AGENTS.md](AGENTS.md), [oca_prod/docs/ai/](oca_prod/docs/ai/README.md) ([llms.txt](llms.txt)): building, setup, data connections, AI cores, tests, troubleshooting |
| Source | https://github.com/datareel/oca_public, tagged releases with source archives; https://ocacore.com/crypto/about.php |

NOTICE: Any program included in this distribution is only for data analysis. Output data should never be
interpreted as any kind of financial advice (see NOTICE). OCA is free software under the GNU GPL v3 or later (see
License below).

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
| .gitignore | build output, caches, local settings and key files |
| .readme_skip | trees `automate/readme_check.sh` does not look inside (the oca_prod copy) |
| AGENTS.md | the guide for AI-assisted work: rules, what is where, the Python version, tests and parity (the C++ guides: oca_prod/AGENTS.md and oca_prod/docs/ai/) |
| CLAUDE.md | imports AGENTS.md for Claude Code |
| GEMINI.md | imports AGENTS.md for Gemini CLI |
| COPYING.LESSER | the GNU LGPL v3 text, for DataReel 7.5.2 (vendored in the oca_prod copy) |
| llms.txt | the index of the AI agent guides (llmstxt.org format) |
| llms-full.txt | both AGENTS.md files and every guide in one file, made by automate/oca_llms_full.py |
| LICENSE | the GNU General Public License version 3 text: OCA is GPL v3 or later |
| NOTICE | the copyright, the GPL grant and its section 7 additional terms (not financial advice, keep the notices, mark modified versions, names and logos); shown by every OCA window's Help > Legal Notices |
| THIRD_PARTY_NOTICES.txt | every bundled or linked component and its license |
| version.txt | the oca_public version |

## Directories

| Directory | What it is for |
|---|---|
| automate/ | cron and operator scripts, the test runner and the README check |
| bash/ | shell environment (`bash/env/set_vars.sh`, the only place paths are set) |
| bin/ | reserved by the initial setup (empty) |
| cpp/ | reserved: the C++ lives in oca_prod |
| data/ | reviewed reference data the programs read |
| docs/ | documents that are not one directory's README |
| oca_prod/ | offline copy of the oca_prod source (synced, never edited here) |
| python/ | the OCA Python packages |

## Build and test

Requirements (RHEL 9 / 10 or another Linux): Python 3.12 with pandas, numpy and Tk; the DataReel 7.5.2 Python wheel
(`datareel-7.5.2-cp312-cp312-linux_x86_64.whl` from https://datareel.com, see python/oca_db/README.md); bash.

    python3 -m pip install --user pandas numpy
    python3 -m pip install --user --no-index datareel-7.5.2-cp312-cp312-linux_x86_64.whl
    . bash/env/set_vars.sh            # OCA_DATA defaults to ~/oca_data; nothing else is set outside this file
    automate/tests/run_tests.sh       # every suite on a scratch OCA_DATA, then readme_check
    automate/oca_run.sh JOB           # one job (the list is at the top of automate/oca_run.sh)

Keys: market data needs none; optional providers read their keys from the environment or the drsecrets helper
(automate/drsecrets.sh, automate/oca_keys.sh). Every trader in this repo is virtual (simulated fills, no orders).

The C++ production version: see `oca_prod/README.md` (CMake 3.16+, GCC 12+, libcurl, OpenSSL, zlib, expat; wxWidgets
3.3 for the windows only):

    cmake -S oca_prod/cpp -B build -DCMAKE_BUILD_TYPE=Release -DOCA_BIN_DIR=$PWD/build/bin
    cmake --build build -j4
    build/bin/oca_selftest

## Notes

- Portable: no host names, IPs or home paths in code, so OCA can move from the workstation to its own cloud VM.
- Database replication is off in oca_public (DEV); production replicates through oca_prod's oca_repl_hub to the backup node.
- Traders use Coinbase only. DEV (this repo and every dev core) uses only the virtual trader (bar simulator);
  paper and live run only in production (oca_prod). Spot is long only; shorts come later through Coinbase futures.
- This repo will be public: never commit keys, tokens, account ids, host names, vendor data or third-party feed
  copies.

## License

Copyright (C) 2022-2026 DataReel Software Development. OCA is free software under the GNU General Public License version
3 or (at your option) any later version ([LICENSE](LICENSE)), with the additional terms in [NOTICE](NOTICE): not
financial advice, keep the notices, mark modified versions, and no rights to the names and logos. DataReel 7.5.2 is LGPL v3 or later
([COPYING.LESSER](COPYING.LESSER)); the other components are listed in [THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
Each source file carries the GPL header with `SPDX-License-Identifier: GPL-3.0-or-later` (vendored `3plibs/` files keep
their own). Every OCA window has Help > Legal Notices (NOTICE) and Help > About OCA. OCA is released as source code
only: no binaries are distributed (owner 12/09).

Only the source code in the official ocacore source distribution is open source under the GPL. Provider data, model
core rules and settings, derived algorithmic code that is not in the distribution, database content, reports and
keys are not part of it and stay private to DataReel Software Development; the data, rules and trading methods any
other user or entity creates with the code stay private to them (see "Scope of this license" in [NOTICE](NOTICE)).
