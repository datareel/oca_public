# oca_cone

The crypto forecast cone of each model (owner 11/18): for each pick at the time its list was made, the range of
outcomes (10-90% and 25-75% bands, median). CIP on hourly bars at 1, 4 and 12 hours and the 23:55 ET flatten; TAM on
daily bars at 1, 3, 7 and 14 days; FAM at 7, 30 and 90 days. The base is the coin's recent hourly volatility (a
random walk); band factors and a BTC-regime lean are fitted on past picks and kept per horizon only where a
walk-forward backtest shows they beat that base out of sample. It describes how this setup's outcomes spread; it is
not a price prediction.

| | |
|---|---|
| Status | being built (phase 7) |
| Language | Python 3.9+ (standard library) |
| Runs from | `python3 -m oca_cone fit | backtest | forecast | score` (no cron yet) |
| Reads | the archive history of each model (`cip_daytrade_top10_` / `tam_top10_` / `fam_top10_<stamp>.csv[.gz]`), hourly bars through oca_market, daily bars from the providers |
| Writes | `$OCA_DATA/var/oca_cone/forecast_model.json` (CIP), `var/oca_cone/<tam|fam>/forecast_model.json`, the forecast feed |
| Databases | Forecast DB (ForecastDay > Session > Forecast > Horizon / Score) is oca_prod's |
| Production version | oca_prod cpp/oca_cone |
| Development version | osa_public python/osa_sip/osa_sip/forecast (the model) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package and its map |
| __main__.py | `python3 -m oca_cone` |
| cli.py | fit, backtest, forecast (the current list's cones into the forecast feed, BTC regime from cip_market.json), score (ended horizons, oca_prod's rule) |
| fit.py | samples from archived lists + hourly bars, band and lean heads, the walk-forward backtest, head selection |
| spec.py | horizons, quantiles, sigma, regimes, the baseline and the cone's evaluation (shared with the C++ cone) |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | unit tests on made-up random walks |
