# oca_cone

The crypto forecast cone: for each CIP pick at the time its list was made, the range of outcomes (10-90% and 25-75%
bands, median) at 1, 4 and 12 hours and at the 23:55 ET flatten. The base is the coin's recent hourly volatility (a
random walk); band factors and a BTC-regime lean are fitted on past picks and kept per horizon only where a
walk-forward backtest shows they beat that base out of sample. It describes how this setup's outcomes spread; it is
not a price prediction. The twin of oca_public's python/oca_cone and oca_db/feeds/forecast.py: forecast_model.json,
the backtest, the cones and the Forecast DB feed are byte-equal (automate/tests/cone_parity.py).

| | |
|---|---|
| Status | step 8b: CIP, TAM and FAM cones built and parity-tested; started by oca_cip_manager and oca_hold_manager |
| Language | C++17 |
| Builds | `oca_cone` -> cpp/bin/oca_cone |
| Runs from | by hand (`oca_cone fit / backtest / forecast / score`) |
| Reads | the CIP archive history (`cip_daytrade_top10_<stamp>.csv[.gz]`), the current list and cip_market.json, hourly bars through the bar cache |
| Writes | `$OCA_DATA/var/oca_cone/forecast_model.json`; forecast and score: `var/oca_db/forecast/<day>.jsonl` (ForecastDay > ForecastRun > Forecast > ForecastHorizon > ForecastScore) |
| Development version | oca_public python/oca_cone |

## Files

| File | What it is for |
|---|---|
| cone.h | spec (horizons, quantiles, sigma, regimes, baseline, evaluate) and fit (archived lists, samples, band and lean heads, walk-forward backtest, head selection) |
| oca_cone.cpp | the program: fit, backtest, forecast (+ the feed), score |

## Build and test

    cmake --build cpp/build --target oca_cone
    automate/tests/cone_parity.py --public <oca_public>/python --dir <scratch> [--seed N --days 45]

## Notes

The forecast's origin is the list's run time (cip_market.json Generated, ET), with the bars closed by then and the
BTC regime of its BTC_Change_24h, so a forecast run late gives the same cones. A bar with a zero close is left
out (no sample, no cone, no score from it). Scores: actual = the close of the last hourly bar that ended at or before
the horizon's end and after the origin.
