# oca_winter

The winter book (owner 12/08; oca_prod cpp/oca_winter's twin, the same files byte for byte): setups from the 12/08
profitability review traded on the coins that have a Coinbase perpetual future, on a virtual perps account with perps
fees, held past midnight. The trend short sells a coin under its 24 and 72 hour averages that fell 3% in 24 hours; the
flush long buys a coin that fell 6% in 4 hours (oi_flush_filter: only with open interest down); the funding short
sells crowded longs (funding z 2 or more). AI shorts (12/09): on an AI policy core whose trade_settings.json has
`ai_shorts` true, the shorts in the AI's newest applied trade plan open here (setup `ai_short`) at their sell price and
work their own stop, target and hold_hours; a newer plan moves them or covers them.

| | |
|---|---|
| Status | development (virtual only) |
| Language | Python 3 |
| Builds | nothing |
| Runs from | automate/oca_run.sh winter_cycle (the trader manager with winter_enabled), or python3 -m oca_winter cycle|status [--now UNIX] |
| Reads | `$OCA_DATA/var/oca_market/candles/{ONE_HOUR,FIVE_MINUTE}`, `var/oca_market/futures/<day>.jsonl`, `trading/winter_settings.json`, `trading/trade_settings.json` (ai_shorts), `agent/<day>/decisions.jsonl`, `agent/policy.json`, `agent/KILL` |
| Writes | `$OCA_DATA/trading/coinbase/virtual_winter/account.json`, `<day>.jsonl` (opened, closed, moved, refused) |
| Production version | oca_prod cpp/oca_winter (winter_parity.py checks both) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| __main__.py | python3 -m oca_winter |
| winter.py | settings, bars and perps reads, the AI plan, exits (stop, target, cover, hold time), entries |
| tests/ | unit tests |

## Build and test

    python3 -m unittest discover -s python/oca_winter/tests -t python

## Notes

Virtual only: it never sends an order. For an AI core set `"trend_short": false, "flush_long": false` in its
winter_settings.json so the book holds only the AI's own shorts. 12/21 fix (oca_prod cf1c580's twin): an AI short works
from the first plan of the unbroken run of plans naming the same coin at the same sell price (before, only a bar after
the newest plan counted, so with a plan every 5 minutes a limit sell almost never filled), never from a bar before that
coin's last AI short closed (account.json ai_closed_at); a replay (--now) reads only the plans up to then; a closed
trade logs its opened time and reason.
