# Building OCA

Rules: [AGENTS.md](../../AGENTS.md) section 1. Reference: [../../cpp/README.md](../../cpp/README.md).

## 1. Tools

| Need | RHEL / Fedora package | Used by |
|---|---|---|
| C++17 compiler (GCC 12 or later) | `gcc-c++` | everything |
| CMake 3.16 or later | `cmake` | the build |
| libcurl | `libcurl-devel` | the market data, news and AI API clients |
| OpenSSL | `openssl-devel` | the Coinbase request signature (JWT), hashes |
| zlib | `zlib-devel` | compressed archives |
| expat | `expat-devel` | the RSS / Atom news feeds |
| wxWidgets 3.3 (static build) | built from source | the windows only; the build skips them when no wx-config is found |

Debian / Ubuntu names: `g++ cmake libcurl4-openssl-dev libssl-dev zlib1g-dev libexpat1-dev`. DataReel 7.5.2 and the
header-only libraries (JSON, ...) are in `cpp/3plibs/`: nothing else to fetch.

## 2. Build

    cmake -S cpp -B cpp/build -DCMAKE_BUILD_TYPE=Release
    nice -n 10 cmake --build cpp/build -j4          # the programs go to cpp/bin
    cpp/bin/oca_selftest                             # "all checks passed"

While OCA runs from `cpp/bin` (managers, windows), build elsewhere and replace programs only with the person's OK:

    cmake -S cpp -B /tmp/oca_build -DOCA_BIN_DIR=/tmp/oca_build/bin -DCMAKE_BUILD_TYPE=Release
    automate/oca_build.sh --dry-run                  # or: builds in cpp/build-stage, lists what would change
    automate/oca_build.sh                            # renames each changed program into cpp/bin (atomic)

A running manager starts itself again into its new program at its first quiet moment (no job running), and every
job runs the new programs from its next run: no restart ([../NO_RESTART.md](../NO_RESTART.md)).

## 3. The windows

The windows (launcher, cockpit, models, trades, trader flow, settings, journal, picks, learn, manual trade) need a
static wxWidgets 3.3 build: pass `-DOCA_WX_CONFIG=/path/to/wx-config` to cmake. Then:

    automate/oca_launcher.sh --check                 # no display needed
    automate/oca_launcher.sh                         # the tile window that starts every other window
    automate/oca_desktop_files.sh                    # GNOME menu entries: dry run; --install adds them

## 4. Done when

`cpp/bin/oca_selftest` passes and `ls cpp/bin` lists oca_cip_run, oca_trader, oca_cores, the managers and (with wx)
the windows. Binaries are never committed.
