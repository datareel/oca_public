# oca_hold

The plan engine OCA TAM (swing trades) and OCA FAM (long holds) share, and the models: candidate coins from the
Coinbase snapshot, daily bars from a disk cache (Coinbase ONE_DAY candles are UTC days), a plan per pick (entry zone
and buy-by, two average-down levels, three sells with expected dates, stop, time stop, max hold), the plan book
followed hour by hour with WATCH / TRIM / SELL warnings, the profiles' watch lists. The twin of oca_public's
python/oca_hold, python/oca_tam and python/oca_fam: every data file is byte-equal to the Python's on the same market
(automate/tests/hold_parity.py).

| | |
|---|---|
| Status | step 7: TAM and FAM built and parity-tested, pages included (oca_pages/hold_pages.h: top 10, public copy, archive, watch lists); not run by cron yet |
| Language | C++17 |
| Builds | `oca_hold` -> cpp/bin/oca_hold |
| Runs from | by hand (`oca_hold tam`, `oca_hold fam`) |
| Reads | the snapshot, daily and hourly Coinbase candles, Fear & Greed, CoinGecko market caps and supply (FAM); `profiles/<user>/watchlists/*.txt`, `etc/profiles.dat`; `etc/oca_tam.json` or `oca_fam.json` every run (cpp/oca_common/model_settings.h: live changes, no restart) |
| Writes | `$OCA_DATA/screeners/<model>/reports/` (tam_top10.csv / fam_top10.csv, tam_candidates.csv, tam_plans.json, tam_summary.json, the pages <key>_top10.inc.html / _top10_public.inc.html / _top10.html, archive/), `screeners/<model>/css/oca_cip.css`, `profiles/<user>/reports/<model>/` (<list>.html / .inc.html, <list>.csv, <list>_plans.json, watchlists.json), `proc/crypto_market_data/daily/<product>.csv` |
| Development version | oca_public python/oca_hold, python/oca_tam, python/oca_fam |

## Files

| File | What it is for |
|---|---|
| hold.h | the engine: market source, daily-bar cache, hourly bars, weekly bars, volume pool, profiles, the Runner and its files |
| oca_hold.cpp | the program: a live run or --replay DIR --now T |
| model_settings_test.cpp | one etc/oca_cip.json / oca_tam.json / oca_fam.json load printed as JSON (automate/tests/model_settings_parity.py) |
| plans.h | plans: creation, tracking, the weekly stop, warnings, time limits, the plan book, cooldowns, what to do now |
| tam.h | OCA TAM: score, rating, reasons, the swing plan's levels and dates, the sell warnings |
| fam.h | OCA FAM: the top 100 by market cap, quality / value / health score, the long hold plan (weekly-close stop, trend-paced sell dates, reviews, 4 year max hold), the sell warnings |

## Build and test

    cmake --build cpp/build --target oca_hold
    automate/tests/hold_parity.py --public <oca_public>/python --dir <scratch> --record --fake --runs 0,26,77,245
    automate/tests/hold_parity.py --public <oca_public>/python --dir <scratch> --record          # live market
    automate/tests/hold_parity.py ... --model fam                                                  # FAM, same options

## Notes

Parity 11/18: the live market (3 runs, 32 coins, no BUY ratings in a falling market) and oca_public's synthetic hold
market (4 runs over 10 days across the DST change: plans issued, filled, expired, sold on a warning, cooldowns, a
watch list): every data file byte-equal after every run.

FAM parity 11/18: synthetic market (4 runs over 3 weeks across the DST change, 84 file checks) and the live market
(3 runs, 64 coins with CoinGecko fundamentals, 255 file checks): byte-equal. The trend line uses libm log on both
sides (numpy's SIMD log differs in the last bit on AVX-512).
