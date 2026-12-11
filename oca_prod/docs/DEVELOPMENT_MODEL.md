# Why OCA has a Python version and a C++ version

OCA (Open Crypto Analysis) is written twice, on purpose: a **Python development version** and a **C++ production
version**. They run the same models with the same names, settings and output files, and parity tests hold them to
the same results byte for byte. Each one is built for a different job.

| | Python development version | C++ production version |
|---|---|---|
| Where | oca_public (`python/`) | oca_prod (`oca_prod/` in oca_public) |
| Built for | development, research, trying new models and rules | production: the live system that runs all day, every day |
| Compile step | none: edit a file and run it | CMake build of C++17 on DataReel 7.5.2 |
| Run time and memory | slower start and run, more memory (the interpreter, pandas, numpy) | fast start and run, low memory and CPU |
| Servers | a workstation or a development machine | sized for cloud servers: more cores and models on a smaller, cheaper server |
| Trading | virtual accounts only | virtual, paper and live (live is switched off in the code until it is turned on on purpose) |
| Windows | Tk | wxWidgets 3.3 (static), the same windows |

## The Python version: for development

Python needs no compiling. A change is a text edit, and the next run uses it: no build, no install, no restart of
anything but the job. That makes it the place to work on OCA:

- **Fast to change.** New indicators, entry rules, risk limits and AI agent prompts are tried in minutes, on a
  development core with its own data and its own virtual account, next to the running system and without touching it.
- **Easy to read and check.** The Python code is the reference: when a question comes up about what a model does,
  the Python says it most plainly, and the C++ must match it.
- **Research tools at hand.** pandas, numpy and the Python ecosystem make backtests, studies and one-off analysis
  quick to write.
- **Runs anywhere Python 3.12 runs,** with no compiler and no build dependencies beyond the DataReel 7.5.2 Python
  wheel for the databases.

The cost is speed and memory: an interpreter, plus pandas and numpy loaded into every job, starts slower, runs
slower and holds more memory than a compiled program. That is fine for development; it is not what a 24/7 system on
a rented server should pay for.

## The C++ version: for production

Crypto trades 24 hours a day, 7 days a week. Production OCA runs its process managers around the clock: a CIP run
every 15 minutes, the traders, the TAM and FAM hold books, news, the AI agent cores, the website export and database
replication to a standby node. The C++ version is built for that:

- **Efficient on cloud servers.** Compiled programs start in milliseconds and use a fraction of the memory and CPU
  of the Python jobs, so one small cloud server runs every model, every core and the managers, with room to spare.
  Less CPU and memory means a smaller, cheaper server, and more strategy cores on the same one.
- **Measured.** One live CIP run of each version on the same machine, a minute apart (12/09/2026):
  the Python run used 8.6 s of CPU and 88 MB of memory, the C++ run 0.6 s of CPU and 29 MB, about 14 times less CPU
  and 3 times less memory for the same output files (the CIP list, entries, stops and targets). CIP alone runs 96 times a day; the traders, hold books, news
  and AI cores run on top of it.
- **Faster for live trading.** In live trading the time from a new price to a decision to an order matters. The C++
  trader reads the market, checks every risk limit and acts without interpreter or library start-up time on each
  cycle, and its run time does not swing the way a garbage-collected interpreter's can.
- **Built for long running.** The process managers, the replication hub and the windows run for days or weeks; the
  C++ programs keep memory flat and are tested for that (file descriptors, child processes, feed size limits).
- **Simple to deploy.** A build makes plain programs in `cpp/bin`. They are built once and copied to every node, so
  each node runs exactly the same binaries, with nothing to install at run time but the system libraries.
- **DataReel 7.5.2 underneath.** The object databases with B-tree and vector indexes, replication and the
  encrypted secrets database come from the DataReel C++ class library, used directly.

The cost is development speed: every change needs a compile, and C++ takes longer to write and review. That is why
new work starts in Python.

## How code moves from Python to C++

1. A model or rule changes in the Python version first, with its unit test, and runs on a development core
   (virtual only) until it has proven itself.
2. It is ported to C++ under the same names, settings keys, file formats and object classes.
3. A parity test in `oca_prod/automate/tests/` runs both versions on the same inputs (recorded market data, fixed
   clocks) and compares every output file byte for byte. The port is done when it shows 0 differences.
4. Only then does the C++ build go to production.

Because both versions write the same files, the Python tools can read production data, and the websites and windows
work with either one.

## Which one should I use?

| You want to | Use |
|---|---|
| learn how the models work, read the code, run a study or a backtest | Python |
| try a new rule, indicator, risk limit or AI prompt | Python, on a development core |
| run OCA on a workstation to watch it work, with no compiler | Python |
| run OCA all day on a cloud server, with the least CPU and memory | C++ |
| run more strategy cores on one server | C++ |
| trade with real money (when you turn it on yourself) | C++ only |

Both are free software under the GNU GPL v3 or later, released as source code only. Research software, not
financial advice (NOTICE).
