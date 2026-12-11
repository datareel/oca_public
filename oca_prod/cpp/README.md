# cpp

The oca_prod C++ programs, their CMake build, and the vendored libraries. Every program builds into `cpp/bin/`.
Programs are added one at a time, each once its port from oca_public is finished and parity-tested.

| | |
|---|---|
| Status | step 4: the base, the object layer, the market database, the API stack, the CIP run, the trader |
| Language | C++17, built with `-ffp-contract=off` (bit-exact with the Python development versions) |
| Builds | `automate/oca_build.sh` (stages, then renames into cpp/bin; safe while the managers run); for development `cmake -S cpp -B cpp/build && cmake --build cpp/build -j4` |

## Files

| File | What it is for |
|---|---|
| CMakeLists.txt | the build: DataReel 7.5.2 (64-bit engine, native types, no replication hooks), the header-only libraries, every program |

## Directories

| Directory | What it is for |
|---|---|
| 3plibs/ | vendored libraries: DataReel 7.4, nlohmann/json |
| bin/ | the built programs (built on each node, never committed) |
| oca_apis/ | the API stack: market data providers, HTTPS client, bar cache, Python-equal records (oca_fetch) |
| oca_db/ | the object database layer every OCA database is built on (FORMAT.md) |
| oca_cone/ | the forecast cone: fit, backtest, the cones of the current list, the Forecast DB feed and scores (cpp/bin/oca_cone) |
| oca_cores/ | the model core registry: production core, dev cores' roots, the paper / live gate (cpp/bin/oca_cores) |
| oca_keys/ | OCA's encrypted key store and where every key comes from (cpp/bin/oca_keys; docs/keys.md) |
| oca_hold/ | TAM and FAM on the hold engine: plans, plan book, watch lists (cpp/bin/oca_hold) |
| oca_journal_app/ | the trading journal window (wx): trades, fills, lessons, refusals, missed wins, loss reviews by day (cpp/bin/oca_journal_app) |
| oca_launcher/ | the app launcher (wx): one tile per OCA window from a plain text config (cpp/bin/oca_launcher) |
| oca_learn/ | the news learning window (wx): the 15% movers, whether the news saw them, catalysts, words, sources (cpp/bin/oca_learn) |
| oca_market_db/ | the market object database (cpp/bin/oca_market_db) |
| oca_cip/ | the CIP model: the run, indicators, peak hours, scores, day trade top 10 (cpp/bin/oca_cip_run) |
| oca_trader/ | the CIP trader: virtual (realistic fills), paper (live book), live read-only (cpp/bin/oca_trader) |
| oca_cockpit/ | the cockpit window (wx): every account, positions, orders, today, round trips, health in real time (cpp/bin/oca_cockpit) |
| oca_common/ | the header-only OCA layer: the 24/7 clock (US Eastern, the OCA day, the flatten, sessions) and the environment |
| oca_managers/ | the process managers: CIP, trader, TAM / FAM, news schedules (cpp/bin/oca_*_manager) |
| oca_news/ | crypto news: ratings, coin match, store, hot list, learning cases, News DB feeds (cpp/bin/oca_news) |
| oca_ops/ | the process check (cpp/bin/oca_ops) |
| oca_pages/ | the pages: the HTML kit and the CIP report, gainers and peak hours fragments (header only) |
| oca_patterns/ | the crypto pattern study (flush reclaim, VWAP hold break, range breakout, flush) and the Patterns DB feed (cpp/bin/oca_patterns) |
| oca_picks_app/ | the picks window (wx): the CIP list with each pick's plan, the trader's verdict and its headlines (cpp/bin/oca_picks_app) |
| oca_regression/ | the CIP regression: how the picks miss, the bounded corrections, the walk-forward check (cpp/bin/oca_regression) |
| oca_settings/ | the settings window (wx): trader, live limits, models, managers, change history + restore (cpp/bin/oca_settings) |
| oca_trader_flow/ | the trader flow window (wx): one lane per coin over the day, replay slider, event log (cpp/bin/oca_trader_flow) |
| oca_trades/ | the trades window (wx): cards, net by day, round trips, days, what works (cpp/bin/oca_trades) |
| oca_winter/ | the winter book: trend shorts and flush longs on the perpetual coins, virtual perps, held past midnight (cpp/bin/oca_winter) |
| oca_manual_trade/ | the manual trade window (wx): enter buys / sells, change and cancel them; the trader works them (cpp/bin/oca_manual_trade) |
| oca_models/ | the models window (wx): CIP, gainers, TAM / FAM, validation, regression, news tables with price charts (cpp/bin/oca_models) |
| oca_selftest/ | the program that checks DataReel 7.5.2 and oca_common work on a node |
| ocamon/ | the OCA windows' shared layer (colours, cards, dialogs, icon, data roots) and the settings store |

## Build and test

    cmake -S cpp -B cpp/build -DCMAKE_BUILD_TYPE=Release
    nice -n 10 cmake --build cpp/build -j4
    cpp/bin/oca_selftest

## Notes

Never overwrite a running binary in place: build, then rename the new file into `cpp/bin`.
