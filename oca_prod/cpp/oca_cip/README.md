# oca_cip

The CIP model (Coins In Play, the crypto version of OSA's SIP) in C++: screen every Coinbase coin, analyze the most
active on 30 days of hourly bars, score them, and build the day trade top 10 timed to each coin's peak hours. The
twin of oca_public's python/oca_cip; every data file it writes is byte-equal to the Python's on the same market
(automate/tests/cip_run_parity.py).

| | |
|---|---|
| Status | step 3: the run and its data files built and parity-tested; the pages (report, gainers, peak hours, public copies) are next; not run by cron yet |
| Language | C++17, header only (oca_cip_run and oca_cip_parity are the programs) |
| Builds | `oca_cip_run` -> cpp/bin/oca_cip_run, `oca_cip_parity` -> cpp/bin/oca_cip_parity |
| Runs from | by hand (the CIP manager comes with step 5) |
| Reads | the market through oca_apis (Coinbase, Kraken, CoinGecko, alternative.me) and the bar cache; `$OCA_DATA/etc/oca_cip.json` every run (cpp/oca_common/model_settings.h: live changes, no restart) |
| Writes | `$OCA_DATA/screeners/cip/reports/` (cip_daytrade_top10.csv, cip_daytrade_levels_24h.csv, cip_candidates.csv, cip_gainers_<1h,4h,24h>.csv, cip_peak_hours.csv, cip_market.json, archive/), `watchlists/cip_daytrade_top10.txt`, the bar cache |
| Development version | oca_public python/oca_cip (pipeline, signals, indicators, daytrade, universe), python/oca_market/peak_hours.py |

## Files

| File | What it is for |
|---|---|
| cip_run.h | one run: the market source (live or a recorded replay), analyze_coin, the market state, every data file, the watch list |
| daytrade.h | the day trade top 10: percentiles, the 24 hour block levels, the score and collapse warnings, the plan, entry style, exit rules |
| frame.h | pandas' CSV writing (column order, dtypes, repr, quoting), numpy round, json.dumps(indent=2) |
| indicators.h | SMA, EMA, VWAP, MACD, RSI, ADX / DI / ATR, Parabolic SAR, the US Eastern day bars |
| oca_cip_parity.cpp | prints the indicators, day bars or peak profile of a candle file for automate/tests/cip_parity.py |
| oca_cip_validate.cpp | the program: validate a past day (yesterday by default), its CSV files and learning records |
| oca_cip_run.cpp | the program: a live run, or --replay DIR --now T |
| pd.h | pandas / numpy arithmetic done the pandas way: ewm, rolling (Kahan), group cumsum, pairwise sum, quantile |
| peak.h | peak hours: the hour-of-week profile, the market profile, the windows, the status now |
| signals.h | the CIP settings, measures, score, plan and reasons |
| validate.h | the validation backtest: a past day's list replayed as the trader trades it, block levels, the learning records |
| universe.h | the snapshot, the universe and its pre-screen score, the gainers lists |

## Build and test

    cmake --build cpp/build --target oca_cip_run oca_cip_parity
    automate/tests/cip_parity.py --public <oca_public>/python --candles <dir of CANDLE files>
    automate/tests/cip_run_parity.py --public <oca_public>/python --dir <scratch> --record   # once, live
    automate/tests/cip_run_parity.py --public <oca_public>/python --dir <scratch>            # again on the recording

## Notes

Parity 11/18: 90,648 indicator and day-bar values and 11,472 peak-profile values on 8 coins x 30 days; a whole live
run (52 coins in the universe, 39 analyzed, 5 day trades) wrote 13 data files byte-equal to the Python. pandas sorts
one column with quicksort: rows that tie exactly may come out in another order there (none in the tests).
