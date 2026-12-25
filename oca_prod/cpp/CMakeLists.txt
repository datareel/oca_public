# CMake build for oca_prod, the OCA (Open Crypto Analysis) production programs (C++ only).
#
# Builds the vendored DataReel 7.5.2 library (3plibs/datareel, release tag 7.5.2; see 3plibs/datareel/VENDORED.txt)
# and every oca_prod program into cpp/bin. Programs are added one at a time as each port from oca_public (the
# Python development side) is finished and parity-tested.
#
#   cmake -S cpp -B cpp/build -DCMAKE_BUILD_TYPE=Release
#   cmake --build cpp/build -j4
#   cpp/bin/oca_selftest            # DataReel 7.5.2 (database, B-tree, vector index) + the OCA clock and env
#
# On the workstation, builds run at nice 10 with -j4 (the load rule). Binaries are built on the workstation only,
# rsynced to the backup node (never built there), and never committed. A running binary is never overwritten in place: build, then rename into cpp/bin.
# Database replication is off for OCA (owner 11/18): no gxrepl hooks; replication is oca_repl_hub only (through the DRLB MUX to the backup node).

cmake_minimum_required(VERSION 3.16)
project(oca_prod CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
# OCA_BIN_DIR: where the programs go (cpp/bin). automate/oca_build.sh builds into a staging folder and renames each
# program into cpp/bin, so a running manager or job never sees a half-written binary
if(NOT OCA_BIN_DIR)
  set(OCA_BIN_DIR ${CMAKE_CURRENT_SOURCE_DIR}/bin)
endif()
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${OCA_BIN_DIR})

# No fused multiply-add anywhere: a contracted expression changes the last bit, and the ports must match the
# Python development versions bit for bit
add_compile_options(-ffp-contract=off)

# DataReel 7.5.2: the 64-bit database engine and native types (the layout every OCA database is created with)
set(DATAREEL_64BIT_DATABASE ON CACHE BOOL "" FORCE)
set(DATAREEL_NATIVE_TYPES ON CACHE BOOL "" FORCE)
set(DATAREEL_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GXREPL_TEST_HOOKS OFF CACHE BOOL "" FORCE)
add_subdirectory(3plibs/datareel datareel EXCLUDE_FROM_ALL)

# Header-only third party libraries
add_library(oca_third_party INTERFACE)
target_include_directories(oca_third_party INTERFACE 3plibs/third_party)

# oca_common: the header-only OCA layer every program includes (the 24/7 clock, the environment and paths)
add_library(oca_common INTERFACE)
target_include_directories(oca_common INTERFACE oca_common)

# oca_selftest: DataReel 7.5.2 and oca_common work on this node
add_executable(oca_selftest oca_selftest/oca_selftest.cpp)
target_compile_definitions(oca_selftest PRIVATE OCA_CLOCK_CASES="${CMAKE_CURRENT_SOURCE_DIR}/oca_common/clock_cases.txt")
target_link_libraries(oca_selftest PRIVATE DataReel::datareel oca_common)

# oca_db: the shared object database layer every OCA database is built on (header only; FORMAT.md)
add_library(oca_db INTERFACE)
target_include_directories(oca_db INTERFACE oca_db)
target_link_libraries(oca_db INTERFACE DataReel::datareel oca_third_party oca_common)

# oca_market_db: the market object database (MarketDay > CoinDay > CandleSet / BookSnapshot / PeakProfile)
add_executable(oca_market_db oca_market_db/oca_market_db.cpp)
target_include_directories(oca_market_db PRIVATE oca_market_db)
target_link_libraries(oca_market_db PRIVATE oca_db)

# oca_db_test: the object layer's tests (store, tree, indexes, export / import round trip, JSONL import, journal)
add_executable(oca_db_test oca_db/oca_db_test.cpp)
target_include_directories(oca_db_test PRIVATE oca_market_db)
target_link_libraries(oca_db_test PRIVATE oca_db)

# ---- the API stack: market data providers (Coinbase, Kraken, CoinGecko), the bar cache, Python-equal records ----
# oca_keys: OCA's encrypted key store (EPDB through epdb_auth_tool; the KMS / vault / command / smart card unlock),
# and where every key comes from (the environment first, then the store; docs/keys.md). Every program that reads a
# key links it through oca_apis
add_library(oca_keys_lib STATIC oca_keys/sysutil.cpp oca_keys/keystore.cpp oca_keys/unlock.cpp oca_keys/key_source.cpp)
target_include_directories(oca_keys_lib PUBLIC oca_keys)
target_link_libraries(oca_keys_lib PUBLIC oca_third_party)
add_executable(oca_keys oca_keys/oca_keys.cpp)
target_link_libraries(oca_keys PRIVATE oca_keys_lib)
# oca_keys_test: the store on scratch EPDB databases (made-up values), the unlock settings, the key source
add_executable(oca_keys_test oca_keys/keys_test.cpp)
target_link_libraries(oca_keys_test PRIVATE oca_keys_lib)

find_package(CURL REQUIRED)
add_library(oca_apis INTERFACE)
target_include_directories(oca_apis INTERFACE oca_apis)
target_link_libraries(oca_apis INTERFACE oca_third_party oca_common oca_keys_lib CURL::libcurl)

# oca_fetch: products / candles (through the bar cache) / book / ticker / markets as JSONL
add_executable(oca_fetch oca_apis/oca_fetch.cpp)
target_link_libraries(oca_fetch PRIVATE oca_apis)

# oca_apis_test: Python repr of floats, the records, the providers on recorded vendor answers (fixtures)
add_executable(oca_apis_test oca_apis/oca_apis_test.cpp)
target_link_libraries(oca_apis_test PRIVATE oca_apis)

# ---- the CIP model (Coins In Play, the crypto SIP), ported from oca_public python/oca_cip ----
add_library(oca_cip INTERFACE)
target_include_directories(oca_cip INTERFACE oca_cip oca_pages)
target_link_libraries(oca_cip INTERFACE oca_apis)

# oca_cip_parity: the C++ CIP numbers printed for the byte comparison with the Python (automate/tests/cip_parity.py)
add_executable(oca_cip_parity oca_cip/oca_cip_parity.cpp)
target_link_libraries(oca_cip_parity PRIVATE oca_cip)
# oca_cip_run: one CIP run (screen, analyze, day trade top 10, data files)
add_executable(oca_cip_run oca_cip/oca_cip_run.cpp)
target_include_directories(oca_cip_run PRIVATE oca_trader)
target_link_libraries(oca_cip_run PRIVATE oca_cip OpenSSL::Crypto)

# ---- the trader: virtual (the realistic fill model), paper (the same model on the live Coinbase book), live (read-only) ----
find_package(OpenSSL REQUIRED)
# cdp_jwt_test: the Coinbase request JWT (ES256 / EdDSA) for a test key (automate/tests/cdp_jwt_check.py)
add_executable(cdp_jwt_test oca_apis/cdp_jwt_test.cpp)
target_link_libraries(cdp_jwt_test PRIVATE oca_apis OpenSSL::Crypto)
add_executable(oca_trader oca_trader/oca_trader.cpp)
target_include_directories(oca_trader PRIVATE oca_trader oca_cores oca_pages)
target_link_libraries(oca_trader PRIVATE oca_cip OpenSSL::Crypto)
# coinbase_broker_test: the live Coinbase broker against a fake Coinbase (no network, no key)
add_executable(coinbase_broker_test oca_trader/coinbase_broker_test.cpp)
target_include_directories(coinbase_broker_test PRIVATE oca_trader)
target_link_libraries(coinbase_broker_test PRIVATE oca_cip OpenSSL::Crypto)
# trader_safety_test: the real money safety items of the 11/21 review (place_unknown, caps, ceilings, write errors)
add_executable(trader_safety_test oca_trader/trader_safety_test.cpp)
target_include_directories(trader_safety_test PRIVATE oca_trader oca_cores oca_pages)
target_link_libraries(trader_safety_test PRIVATE oca_cip OpenSSL::Crypto)
# similar_test: similar.h's history and summaries (automate/tests/similar_parity.py)
add_executable(similar_test oca_trader/similar_test.cpp)
target_include_directories(similar_test PRIVATE oca_trader)
target_link_libraries(similar_test PRIVATE oca_cip OpenSSL::Crypto)

# sim_findings_test: the 12/23 simulator night's trader fixes (btc_crash_cancel, news_exit, bars_fallback.h)
add_executable(sim_findings_test oca_trader/sim_findings_test.cpp)
target_include_directories(sim_findings_test PRIVATE oca_trader oca_cores oca_pages)
target_link_libraries(sim_findings_test PRIVATE oca_cip OpenSSL::Crypto)
# live_safeguards_test: the 12/10/2026 live switch (levels, the mode gate) and the order throttle
add_executable(live_safeguards_test oca_trader/live_safeguards_test.cpp)
target_include_directories(live_safeguards_test PRIVATE oca_trader)
target_link_libraries(live_safeguards_test PRIVATE oca_cip OpenSSL::Crypto)

# early_signals_test: early_signals.h's reads (order flow, volume, BTC 4h, ET window, unlocks) on a scratch folder
add_executable(early_signals_test oca_trader/early_signals_test.cpp)
target_include_directories(early_signals_test PRIVATE oca_trader)
target_link_libraries(early_signals_test PRIVATE oca_cip OpenSSL::Crypto)
# entry_gates_test: the downtrend gate on every bar window of a CANDLE file (automate/tests/entry_gates_parity.py)
add_executable(entry_gates_test oca_trader/entry_gates_test.cpp)
target_include_directories(entry_gates_test PRIVATE oca_trader)
target_link_libraries(entry_gates_test PRIVATE oca_cip OpenSSL::Crypto)
# oca_shorts: the short side through Coinbase US futures (the virtual futures broker)
add_executable(oca_shorts oca_trader/oca_shorts.cpp)
target_include_directories(oca_shorts PRIVATE oca_trader)
target_link_libraries(oca_shorts PRIVATE oca_cip OpenSSL::Crypto)

# oca_winter: the winter book (12/08): trend shorts and flush longs on the perpetual coins, virtual perps only
add_executable(oca_winter oca_winter/oca_winter.cpp)
target_include_directories(oca_winter PRIVATE oca_common)
target_link_libraries(oca_winter PRIVATE oca_cip)

# oca_ops: the process check of a data root (cpp/bin/oca_ops check)
# oca_secrets_export: drsecrets.sh's value step (the CSV listing -> export lines / check table), replacing its inline Python
add_executable(oca_secrets_export oca_ops/oca_secrets_export.cpp)
add_executable(oca_ops oca_ops/oca_ops.cpp)
target_link_libraries(oca_ops PRIVATE oca_apis)
# oca_alert_watch: the readiness and news database alerts (after the process check, automate/oca_run.sh check)
add_executable(oca_alert_watch oca_ops/oca_alert_watch.cpp)
target_link_libraries(oca_alert_watch PRIVATE oca_apis)
# oca_hourly_report: the hourly CIP trades / P/L / validation / confidence report (automate/oca_run.sh hourly_report)
add_executable(oca_hourly_report oca_ops/oca_hourly_report.cpp)
target_link_libraries(oca_hourly_report PRIVATE oca_apis)
# oca_banner: the site's news and maintenance banners (automate/oca_banner.sh)
add_executable(oca_banner oca_ops/oca_banner.cpp)
target_link_libraries(oca_banner PRIVATE oca_cip)

# oca_db: the object databases of the shared spec (cip, learn, news, news_learn, patterns)
add_executable(oca_db_tool oca_db/oca_db.cpp)
set_target_properties(oca_db_tool PROPERTIES OUTPUT_NAME oca_db)
target_link_libraries(oca_db_tool PRIVATE oca_db)
# oca_repl_hub: the database replication (DataReel 7.4 gxObjRepl, one node per host, through the DRLB 2.2 MUX;
# personal 11/20/2026); claude_code_docs OSA_OCA_REPL_MUX_PLAN_20261120.md
add_executable(oca_repl_hub oca_ops/oca_repl_hub.cpp)
target_include_directories(oca_repl_hub PRIVATE oca_market_db)
target_link_libraries(oca_repl_hub PRIVATE oca_db ZLIB::ZLIB)
# oca_feed: the database feeds from production's files (cip runs, trader ledgers)
add_executable(oca_feed oca_db/oca_feed.cpp)
target_include_directories(oca_feed PRIVATE oca_trader)
target_link_libraries(oca_feed PRIVATE oca_db oca_cip OpenSSL::Crypto)

# ---- TAM / FAM on the hold engine ----
add_executable(oca_hold oca_hold/oca_hold.cpp)
target_include_directories(oca_hold PRIVATE oca_hold oca_trader)
target_link_libraries(oca_hold PRIVATE oca_cip OpenSSL::Crypto)
# model_settings_test: one etc/oca_<model>.json load printed as JSON (automate/tests/model_settings_parity.py)
add_executable(model_settings_test oca_hold/model_settings_test.cpp)
target_include_directories(model_settings_test PRIVATE oca_hold oca_trader)
target_link_libraries(model_settings_test PRIVATE oca_cip OpenSSL::Crypto)

# ---- the model core registry ($OCA_DATA/cores/registry.json + cores/<name>/core.json, oca_public's same files) ----
add_executable(oca_cores oca_cores/oca_cores.cpp)
target_include_directories(oca_cores PRIVATE oca_cores oca_apis)
target_link_libraries(oca_cores PRIVATE oca_third_party oca_common oca_apis)

# ---- the forecast cone (oca_public python/oca_cone's twin) and its Forecast DB feed ----
find_package(ZLIB REQUIRED)
add_executable(oca_cone oca_cone/oca_cone.cpp)
target_include_directories(oca_cone PRIVATE oca_cone oca_trader)
target_link_libraries(oca_cone PRIVATE oca_db oca_cip OpenSSL::Crypto ZLIB::ZLIB)

# ---- the process managers (owner 11/19: the model cycles run under managers; cron keeps only `ensure`) ----
foreach(mgr oca_cip_manager oca_trader_manager oca_hold_manager oca_news_manager)
  add_executable(${mgr} oca_managers/oca_managers.cpp)
  target_compile_definitions(${mgr} PRIVATE OCA_MANAGER_NAME="${mgr}")
  target_include_directories(${mgr} PRIVATE oca_managers oca_cores)
  target_link_libraries(${mgr} PRIVATE oca_third_party oca_common)
endforeach()
# job_env_test: the managers' job environment allowlist (manager.h scrub_job_env, review 11/21)
add_executable(job_env_test oca_managers/job_env_test.cpp)
target_compile_definitions(job_env_test PRIVATE OCA_MANAGER_NAME="job_env_test")
target_include_directories(job_env_test PRIVATE oca_managers oca_cores)
target_link_libraries(job_env_test PRIVATE oca_third_party oca_common)
# manager_alert_test: the managers' phone alerts (manager.h job_alerts / push_alert, osa_prod alert_trouble's twin)
add_executable(manager_alert_test oca_managers/manager_alert_test.cpp)
target_compile_definitions(manager_alert_test PRIVATE OCA_MANAGER_NAME="manager_alert_test")
target_include_directories(manager_alert_test PRIVATE oca_managers oca_cores)
target_link_libraries(manager_alert_test PRIVATE oca_third_party oca_common)

# event_bus_test: the CIP manager's OSA event bus watch (manager.h event_bus, 12/08/2026)
add_executable(event_bus_test oca_managers/event_bus_test.cpp)
target_compile_definitions(event_bus_test PRIVATE OCA_MANAGER_NAME="event_bus_test")
target_include_directories(event_bus_test PRIVATE oca_managers oca_cores)
target_link_libraries(event_bus_test PRIVATE oca_third_party oca_common)

# self_update_test: a manager starts itself again into a new build (manager.h self_update, 12/23/2026)
add_executable(self_update_test oca_managers/self_update_test.cpp)
target_compile_definitions(self_update_test PRIVATE OCA_MANAGER_NAME="self_update_test")
target_include_directories(self_update_test PRIVATE oca_managers oca_cores)
target_link_libraries(self_update_test PRIVATE oca_third_party oca_common)

# supervise_test: the production CIP manager's supervisor (manager.h supervise, automate/oca_supervise.sh once a minute)
add_executable(supervise_test oca_managers/supervise_test.cpp)
target_compile_definitions(supervise_test PRIVATE OCA_MANAGER_NAME="supervise_test")
target_include_directories(supervise_test PRIVATE oca_managers oca_cores)
target_link_libraries(supervise_test PRIVATE oca_third_party oca_common)

# oca_news_fetch: the crypto news API stack (oca_apis/news.h; oca_public python/oca_apis/news), one read as JSONL
find_package(EXPAT REQUIRED)
add_executable(oca_news_fetch oca_apis/oca_news_fetch.cpp)
target_link_libraries(oca_news_fetch PRIVATE oca_apis OpenSSL::Crypto EXPAT::EXPAT)
# oca_news: crypto news store, ratings, coin match, hot list, learning cases, the News DB feeds
add_executable(oca_news oca_news/oca_news.cpp)
target_include_directories(oca_news PRIVATE oca_news oca_trader)
target_link_libraries(oca_news PRIVATE oca_db oca_cip OpenSSL::Crypto EXPAT::EXPAT)
# oca_cip_validate: the CIP validation backtest of a past day (the learning records the regression reads)
add_executable(oca_cip_validate oca_cip/oca_cip_validate.cpp)
target_include_directories(oca_cip_validate PRIVATE oca_trader)
target_link_libraries(oca_cip_validate PRIVATE oca_cip OpenSSL::Crypto ZLIB::ZLIB gmp)
# oca_market_follow: the production market data download pass (products, current-day candles, books, futures)
add_executable(oca_market_follow oca_market_db/oca_market_follow.cpp)
target_include_directories(oca_market_follow PRIVATE oca_trader)
target_link_libraries(oca_market_follow PRIVATE oca_cip OpenSSL::Crypto)
# trade_prints_test: trade_prints.h's summary of a trades file (automate/tests/trade_prints_parity.py)
add_executable(trade_prints_test oca_market_db/trade_prints_test.cpp)
target_link_libraries(trade_prints_test PRIVATE oca_cip)
# oca_regime: the crypto market regime (BTC drawdown from its 365 day high) after each market_follow pass
add_executable(oca_regime oca_market_db/oca_regime.cpp)
target_include_directories(oca_regime PRIVATE oca_trader)
target_link_libraries(oca_regime PRIVATE oca_cip OpenSSL::Crypto)

# ---- the regression: how the CIP picks miss and the bounded corrections (oca_public python/oca_regression) ----
add_executable(oca_regression oca_regression/oca_regression.cpp)
target_include_directories(oca_regression PRIVATE oca_regression oca_trader)
target_link_libraries(oca_regression PRIVATE oca_db oca_cip OpenSSL::Crypto)

# ---- the crypto pattern study and the Patterns DB feed (oca_public python/oca_patterns) ----
add_executable(oca_patterns oca_patterns/oca_patterns.cpp)
target_include_directories(oca_patterns PRIVATE oca_patterns oca_trader)
target_link_libraries(oca_patterns PRIVATE oca_db oca_cip OpenSSL::Crypto)
# oca_loss_review: the daily loss review of both books (oca_public python/oca_trader/loss_review.py)
add_executable(oca_loss_review oca_trader/oca_loss_review.cpp)
target_include_directories(oca_loss_review PRIVATE oca_trader oca_patterns oca_news)
target_link_libraries(oca_loss_review PRIVATE oca_db oca_cip OpenSSL::Crypto)

# ---- the OCA windows (OSA's monitor GUIs carried over): native wxWidgets, a static wx 3.3 build ----
# ocamon_store: the settings window's store (settings_store.h, no GUI); settings_store_test drives it for
# automate/tests/settings_store_parity.py
add_library(ocamon_store INTERFACE)
target_include_directories(ocamon_store INTERFACE ocamon oca_managers oca_trader)
target_link_libraries(ocamon_store INTERFACE oca_apis)
add_executable(settings_store_test ocamon/settings_store_test.cpp)
target_link_libraries(settings_store_test PRIVATE ocamon_store)

# Pass -DOCA_WX_CONFIG=/path/to/wx-config, or it is looked for in ~/3plibs/wxWidgets-3.3.4_epdb_rhel<N>/bin
set(OCA_WX_CONFIG "" CACHE FILEPATH "wx-config of the static wxWidgets build for the OCA windows")
if(NOT OCA_WX_CONFIG)
  if(EXISTS /etc/os-release)
    file(STRINGS /etc/os-release _oca_ver REGEX "^VERSION_ID=")
  endif()
  string(REGEX MATCH "[0-9]+" _oca_major "${_oca_ver}")
  set(_oca_wx "$ENV{HOME}/3plibs/wxWidgets-3.3.4_epdb_rhel${_oca_major}/bin/wx-config")
  if(EXISTS "${_oca_wx}")
    set(OCA_WX_CONFIG "${_oca_wx}" CACHE FILEPATH "" FORCE)
  endif()
endif()
if(OCA_WX_CONFIG)
  # the wx build's own folder as its prefix (<prefix>/bin/wx-config), so a build copied from a container works
  get_filename_component(_wx_bin "${OCA_WX_CONFIG}" DIRECTORY)
  get_filename_component(_wx_prefix "${_wx_bin}" DIRECTORY)
  execute_process(COMMAND ${OCA_WX_CONFIG} --prefix=${_wx_prefix} --static=yes --cxxflags core,base
                  OUTPUT_VARIABLE _wx_cxx OUTPUT_STRIP_TRAILING_WHITESPACE)
  execute_process(COMMAND ${OCA_WX_CONFIG} --prefix=${_wx_prefix} --static=yes --libs core,base
                  OUTPUT_VARIABLE _wx_libs OUTPUT_STRIP_TRAILING_WHITESPACE)
  separate_arguments(_wx_cxx UNIX_COMMAND "${_wx_cxx}")
  separate_arguments(_wx_libs UNIX_COMMAND "${_wx_libs}")
  add_library(ocamon_view STATIC ocamon/view_common.cpp)
  target_compile_options(ocamon_view PUBLIC ${_wx_cxx})
  target_include_directories(ocamon_view PUBLIC ocamon)
  target_link_libraries(ocamon_view PUBLIC oca_third_party oca_common ${_wx_libs})
  # the Help menu's Legal Notices / About text: the repo's NOTICE and version.txt, embedded at build time
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/../NOTICE
               ${CMAKE_CURRENT_SOURCE_DIR}/../version.txt)
  file(READ ${CMAKE_CURRENT_SOURCE_DIR}/../NOTICE OCA_NOTICE_TEXT)
  file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/../version.txt OCA_VERSION_TEXT LIMIT_COUNT 1)
  configure_file(ocamon/oca_notice_text.h.in ${CMAKE_CURRENT_BINARY_DIR}/generated/oca_notice_text.h @ONLY)
  target_include_directories(ocamon_view PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/generated)
  set(OCA_WINDOWS oca_settings oca_cockpit oca_trader_flow oca_trades oca_models oca_manual_trade oca_launcher oca_journal_app oca_picks_app oca_learn)
  foreach(prog ${OCA_WINDOWS})
    add_executable(${prog} ${prog}/${prog}.cpp)
    target_link_libraries(${prog} PRIVATE ocamon_view ocamon_store)
  endforeach()
  target_link_libraries(oca_manual_trade PRIVATE oca_cip OpenSSL::Crypto)     # manual.h's checks (planner.h)
  # roots_fresh_test: a new core appears in an open window's core picker (view_common KeepRootsFresh, 12/23/2026)
  add_executable(roots_fresh_test ocamon/roots_fresh_test.cpp)
  target_link_libraries(roots_fresh_test PRIVATE ocamon_view)
  message(STATUS "OCA windows: ${OCA_WINDOWS} (wx-config ${OCA_WX_CONFIG})")
else()
  message(STATUS "OCA windows skipped: no static wxWidgets (set OCA_WX_CONFIG)")
endif()
