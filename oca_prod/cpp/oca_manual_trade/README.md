# oca_manual_trade

The manual trade window (OSA's osa_manual_trade carried over): a person enters buys and sells and changes or cancels
them; the trader places and works them on its next cycle (within a minute; cpp/oca_trader/manual.h, the twin of
oca_public's oca_trader/manual.py). The window never talks to Coinbase: it writes ticket files and the trader does
the rest.

| | |
|---|---|
| Status | production (virtual and live preview; live tickets wait for the live go) |
| Language | C++17, wxWidgets 3.3 (static) |
| Builds | `oca_manual_trade` -> cpp/bin/oca_manual_trade |
| Runs from | by hand: `cpp/bin/oca_manual_trade [--data DIR] [--core NAME] [--mode MODE] [--coin PRODUCT] [--side buy|sell]` |
| Reads | `trading/coinbase/<mode>/manual/status.json`, `account.json`, `trading/KILL`, `trading/trade_settings.json`, `screeners/cip/reports/` (the coin list), `var/oca_market/products/<day>.jsonl` (prices), `var/oca_market/candles/FIVE_MINUTE/<day>/` (the chart) |
| Writes | `trading/coinbase/<mode>/manual/tickets/<id>.json` (Place), `<id>.change.<n>.json` (Change), `<id>.cancel` (Cancel) |
| Development version | oca_public python/oca_trader/manual.py (the ticket logic) |

## Files

| File | What it is for |
|---|---|
| oca_manual_trade.cpp | the window: the ticket form (coin, Buy / Sell, Limit / Market, 9 tranches in coins or dollars, stop, 9 targets, duration, note), the live check and summary (manual.h's own checks), Place / Change / Cancel, the tickets and manual holdings, the coin's prices with the ticket's levels |

## Build and test

    automate/oca_build.sh oca_manual_trade oca_trader
    automate/tests/manual_parity.py ...          # the ticket logic, C++ against oca_public (see automate/tests)

## Notes

A ticket: a ladder of limit buys (or one market buy) with an optional stop and sell targets for what fills (brackets
when both), or a ladder of sells of coins manual tickets bought. Manual trades are outside the trader's limits and
never flattened; the kill switch holds new manual buys; the CIP trader keeps out of a coin with a manual ticket or
holding. Live: a red confirmation; live_max_order_dollars still caps every buy; the live trader works live tickets
only once live trading is on (the owner's go). Double click a manual holding to fill a sell ticket for it.
