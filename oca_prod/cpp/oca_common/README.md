# oca_common

The header-only OCA layer every oca_prod program includes. The clock is the C++ twin of open_crypto's
`oca_market/sessions.py` and `oca_cip/daytrade.py trading_day` (oca_public's `oca_common` after the port): all times
US Eastern, the OCA day = the US Eastern calendar day, the flatten at 23:55 ET, a run after the flatten plans for the
next day, Saturday and Sunday are the weekend. US Eastern comes from the US daylight saving rule (2007 on), so no
program depends on the node's TZ or tz database.

| | |
|---|---|
| Status | production (step 1) |
| Language | C++17, header only |
| Builds | cmake INTERFACE target `oca_common` |
| Reads | `$OCA_DATA/etc/oca.env` (oca_env.h); `etc/oca_cip.json`, `oca_tam.json`, `oca_fam.json` (model_settings.h) |
| Writes | `var/oca_settings_problems.json` (model_settings.h: the refused settings files) |
| Development version | open_crypto python/get_market_data/oca_market/oca_market/sessions.py, python/oca_cip/oca_cip/daytrade.py (oca_public oca_common later) |

## Files

| File | What it is for |
|---|---|
| clock_cases.txt | 5,236 golden cases from the Python clock (DST edges 2007-2040, random instants, midnight and the flatten); oca_selftest checks every one |
| gen_clock_cases.py | writes clock_cases.txt from the Python clock (run from the Python checkout's python/ folder) |
| oca_clock.h | to_et, et_to_utc, plan_day, oca_day, day_bounds, flatten_at, stamp, hour_of_week, how_label, sessions_at, primary_session, parse_hhmm |
| model_settings.h | the live model settings files etc/oca_cip.json, oca_tam.json, oca_fam.json (oca_public oca_common/model_settings.py's twin): read every run, flags > file > defaults, a bad file refused whole and recorded in var/oca_settings_problems.json |
| oca_env.h | OCA_HOME / OCA_DATA / OCA_CORE, the data folders (etc, db, var, proc, logs, cores), the oca.env reader |
| oca_main_guard.h | an exception out of main (or a thread) ends the program with one ERROR line and exit 70, never an abort and core (review 11/21 S13); each program's main file includes it |
| oca_args.h | checked numbers for command line options (to_int, to_num): a bad value is an error naming the option, never a silent 0 (review 11/21) |

## Build and test

    cmake --build cpp/build --target oca_selftest && cpp/bin/oca_selftest

## Live model settings files

Every CIP, TAM and FAM run reads its file at the start (no restart; a key left out keeps its default):

| File | Program | Keys |
|---|---|---|
| etc/oca_cip.json | oca_cip_run | source, quotes, min_quote_volume, min_price, include_stablecoins, candidates, always, hourly_days, min_bars, fresh_bars, breakout_hours, min_score, daytrade_top, daytrade_min_score, daytrade_lookback, peak_threshold, peak_soon_hours, max_spread_pct, min_depth_usd, book, gainers_top, gainers_min_change, flatten_time, weekend_size, keep_runs |
| etc/oca_tam.json | oca_hold tam | pool, min_quote_volume, history_days, min_bars, top, min_score, buy_days, pullback_days, max_hold_days, max_stop_pct, cooldown_days, keep_runs |
| etc/oca_fam.json | oca_hold fam | pool, min_quote_volume, min_market_cap, history_days, min_bars, top, min_score, buy_days, accumulate_days, max_hold_days, review_days, cooldown_days, keep_runs |

A file with an unknown key, a wrong type or bad JSON is refused whole: the run logs an ERROR line and uses the
defaults, and `oca_ops check` shows a WARN (area settings) until the file is good again. Test:
`automate/tests/model_settings_parity.py` (against oca_public's loader).
