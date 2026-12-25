# oca_winter

The winter book (owner 12/08: "lets get all fixes build, testing and installed today"): two setups from the 12/08
profitability review, traded on the coins that have a Coinbase perpetual future, on a virtual perps account with perps
fees, held past midnight (the CIP day book flattens at 23:55; these setups need 12 to 24 hours). The trend short sells
a coin under its 24 and 72 hour averages that fell 3% in 24 hours and holds 24 hours (5% stop); the flush long buys a
coin that fell 6% in 4 hours and holds 12 hours (10% stop). The trader manager runs it every cycle when its config has
`winter_enabled`; each coin's newest closed hourly bar is checked once.

AI shorts (12/09): on an AI policy core whose trading/trade_settings.json has `ai_shorts` true (the owner's switch; the
AI cannot self-tune it), the shorts in the AI's newest applied trade plan (agent/<day>/decisions.jsonl, entries with
`side` "short": sell, stop, target, dollars, hold_hours) open in this book as setup `ai_short` when a closed 5 minute bar
after the plan trades at the sell price, then work their stop and target (and hold_hours). A newer plan that names an
open short again moves its stop and target; `{"side": "short", "cover": true}` covers it at the next price. Only the
perpetual coins; the agent's KILL file stops new ones; its policy cap max_position_dollars caps the size; the winter
max_open does not count them. For an AI core set `"trend_short": false, "flush_long": false` in its
winter_settings.json so the book holds only the AI's own shorts. 12/21 fix: an AI short works from the first plan of the unbroken run of plans naming the same coin at the same sell price (before, only a bar after the newest plan counted, so with a plan every 5 minutes a limit sell almost never filled), never from a bar before that coin's last AI short closed (account.json ai_closed_at); a replay (--now) reads only the plans up to then.

| | |
|---|---|
| Status | production (virtual only, 12/08) |
| Language | C++17 |
| Builds | `oca_winter` -> cpp/bin/oca_winter |
| Runs from | oca_trader_manager winter_cycle (automate/oca_run.sh winter_cycle), or by hand: automate/oca_run.sh winter status |
| Reads | `$OCA_DATA/var/oca_market/candles/{ONE_HOUR,FIVE_MINUTE}/<day>/<P>.jsonl`, `var/oca_market/futures/<day>.jsonl`, `trading/winter_settings.json`, `trading/trade_settings.json` (ai_shorts), `agent/<day>/decisions.jsonl`, `agent/policy.json`, `agent/KILL` |
| Writes | `$OCA_DATA/trading/coinbase/virtual_winter/account.json`, `<day>.jsonl` (opened, closed, moved, refused) |
| Development version | oca_public python/oca_winter |

## Files

| File | What it is for |
|---|---|
| oca_winter.cpp | the program: settings, bar loading, exits (stop on closed 5 minute bars, then the hold time), entries on new hourly bars |

## Build and test

    cmake --build cpp/build --target oca_winter
    OCA_DATA=<scratch copy> cpp/bin/oca_winter cycle --now <unix>

## Notes

trading/winter_settings.json keys (all optional): enabled, start_cash 25000, trade_dollars 2000, fee_pct 0.05,
slippage_pct 0.05, max_open 6, trend_short, flush_long, trend_drop_pct 3, trend_stop_pct 5, trend_hold_h 24,
flush_drop_pct 6, flush_stop_pct 10, flush_hold_h 12, skip ["PAXG"]; 12/08 early-signals keys (off by default):
oi_flush_filter (the flush long needs the newest daily open interest change to be down), funding_short (short when
funding is funding_z 2 standard deviations over its 72 hour mean; funding_hold_h 24, funding_stop_pct 6). Coinbase
reports perp open interest about once a day. Replay 11/20-12/08: flush long +2.5%/trade, with the filter +2.8%;
funding short +0.6%. Off: `"enabled": false` or drop winter_enabled
from etc/oca_trader_manager.json. Virtual only: it never sends an order.
