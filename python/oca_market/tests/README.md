# tests

oca_market unit tests on made-up bars.

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| test_follow.py | yesterday's files rewritten once when missing or older than the day's end, the new day's first bar is not a failure |
| test_bars.py | day caching (past days once, today fresh), ranges inside a day, book and product snapshots, to_frame |
| test_peak_hours.py | open_crypto's session and peak-hour cases, unchanged |
| test_regime.py | regime states, since, override, config refusals, refresh writes + carries the hourly values, one history line per state/day |
