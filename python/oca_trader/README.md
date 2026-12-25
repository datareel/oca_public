# oca_trader

The OCA CIP trader: it trades the CIP day trade top 10 inside each coin's peak hours, with entry modes (full,
scale in, bottom), bracket exits (ladder, split, target 1), the stop to break-even after the first targets, the
23:55 ET flatten, the risk limits, the kill switch and AGBRF (the goal based risk factor). Ported from open_crypto's
broker package (itself a port of the OSA SIP/Webull trader). DEV (owner 11/18): oca_public trades the virtual broker
only; paper and live run in production (oca_prod), and `settings.check_mode` refuses them here.

| | |
|---|---|
| Status | being built (phase 4) |
| Language | Python 3.9+ (pandas) |
| Runs from | `python3 -m oca_trader cycle --mode virtual` (by hand; no cron yet) |
| Reads | `$OCA_DATA/screeners/cip/reports/cip_daytrade_top10.csv`, `$OCA_DATA/trading/trade_settings.json`, 5 minute Coinbase bars, Coinbase product facts |
| Writes | `$OCA_DATA/trading/coinbase/virtual/` and `virtual_futures/` (account.json, `<day>.jsonl` ledgers), `$OCA_DATA/trading/KILL`, `$OCA_DATA/screeners/cip/trader/` |
| Databases | Learning DB (TradeDay > Trade > Fill / Exit / Lesson) is oca_prod's; the ledgers are its input |
| Production version | oca_prod cpp/oca_trader |
| Development version | open_crypto python/oca_cip/oca_cip/broker (reference only); osa_public broker/virtual.py (the fill model) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| __main__.py | `python3 -m oca_trader` |
| agbrf.py | the adjustable goal based risk factor: risk per trade, overtrading guard, goal stops |
| futures.py | Coinbase US futures: the contract a spot plan shorts, contracts, margin, liquidation estimate, stop inside liquidation, funding |
| hold_trader.py | the TAM / FAM hold trader: each model's plan book followed on its own virtual account (trading/coinbase/virtual_<model>/: account, hold_book.json, day ledgers); `python3 -m oca_trader hold --model tam|fam`, run after each model run |
| human.py | human controls from the OCA windows: today's controls (pause entries, block a coin, size factor) and one-shot commands (cancel buys, sell now, cancel an order, raise a stop) in <mode>/human/; the trader reads them every cycle |
| cli.py | the commands (check, cycle, flatten, status, goal, report, kill, unkill, reset-virtual), the broker and its product facts |
| ledger.py | the day ledger (JSONL) and the state built from it: orders, holdings, fills |
| planner.py | the trader universe gates, position size, order intents, client order ids |
| report.py | the trader page from the ledgers |
| entry_gates.py | entry gates measured before they act: market_character (bot / panic / fomo / normal on the 5 minute bars, the Market_Character read); downtrend (under VWAP + EMA20, SAR down) and regime (regime.json says bear: no new longs) = `gate_flag` ledger line in record mode (default; block only with the owner's OK); `study` = how flagged trades ended; `backtest --ledgers DIR` = the gate replayed on past ledgers at each entry decision; news_exits: the breaking.json hack / delisting / insolvency headlines naming a held coin (news_exit, default act: sold at the market) |
| loss_review.py | the daily loss review of both books: fills, plan, 5 min technicals (at the entry decision, the fill and the exit), candles, hourly setups, BTC move, regime, news, after-exit moves, likely causes; trading/coinbase/<book>/losses/<day>.jsonl + .md (internal only) |
| manual.py | manual trades: a person's tickets (buy ladders with stop and targets, sells of manual coins, changes, cancels) in <mode>/manual/tickets, worked after every cycle, own ledger manual.jsonl and status.json; the CIP trader keeps out of a manual coin |
| risk.py | entry checks, daily loss, the kill switch |
| bars_fallback.py | a real trader cycle's 5 minute bars when the providers are down (the 12/23 simulator night; oca_prod bars_fallback.h twin): bars_net_budget_sec (30) of downloads a cycle, no second try after a failed download, then market_follow's cache var/oca_market/candles/FIVE_MINUTE (newest bar 30 min old at most) |
| early_signals.py | the 12/08 early-signals entry gates (oca_prod early_signals.h twin): chase_gate, flow_gate, btc_gate, unlock_gate (off / record / block, all off by default) and their reads (prints buy share, 2% book depth ratio, BTC 4 hour change, token unlocks); btc_crash (btc_crash_cancel, default act: BTC 2% under its 60 minute high cancels the working buys and places none) |
| shorts.py | the short side: futures scan of CIP, SHORT WATCH plans, the short trader (entries, brackets, gates, flatten) |
| similar.py | similar setups before each entry (owner 11/23): the setup's features against the past closed trades and entered validation records; a similar_setups ledger line per coin and day; the conditions score on the same line (recorded only); similar_gate record / block / off, similar_min_n |
| settings_catalog.py | every TradeSettings field with its group, kind, default and help, read from settings.py (the settings window never drifts from the code) |
| settings_store.py | load / check / save / restore trade_settings.json: trader checks, a note, backup + change record in $OCA_DATA/db/settings; `check`, `history`; the impact lines |
| settings_gui.py | the Tk settings window (automate/oca_settings_gui.sh): Trader (settings by group), Models (CIP / TAM / FAM files) and Managers (process manager files) tabs with impact panels, change history of every file + restore; downtrend_gate block needs a typed BLOCK |
| peak_layer.py | which peak_overlays layer a pass takes (oca_prod peak_layer.h's twin): the market profile's peak hours (screeners/cip/reports/cip_peak_hours.csv, activity 1.2 or more) = peak, the hour before or after = shoulder, else off_peak; weekend on Saturday and Sunday ET when set |
| settings.py | trade settings (shared keys with oca_prod, including the virtual_* fill model), the regime overlays (trade_settings_<state>.json: OVERLAY_KEYS only, never live; a settings_overlay ledger line when it changes), max_losses_per_day, paths, the DEV mode gate; peak_overlays (11/25, OSA's session overlays): layers peak / shoulder / off_peak / weekend of OVERLAY_KEYS, with_peak_layer, never live, kept out of the dataclass fields |
| strategy.py | entry and exit modes from the 5 minute reads, targets, break-even |
| trader.py | one cycle: sync fills, manage exits, new entries, flatten, yesterday's leftovers; the peak layer laid over the settings at the start of each pass (a peak_layer ledger line when it changes); an ai_trader plan that moved its buy reprices the unfilled entry (cancelled, placed again as b1r1, b1r2, ...; oca_prod trader.h reprice_due) |
| virtual_futures.py | the virtual futures broker: the fill model plus margin, liquidation, hourly funding, fees |
| virtual.py | the virtual broker: OSA's realistic fill model for crypto, Coinbase rejects, optional API failures |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | open_crypto's trader tests on the virtual broker, the fill model tests, the pytest compatibility helper |

## Build and test

    automate/tests/run_tests.sh oca_trader
    . bash/env/set_vars.sh && python3 -m oca_trader check --mode virtual

## Notes

- The fill model's knobs are `virtual_*` keys in trade_settings.json (see settings.py); `virtual_api_fail_pct` is 0
  by default (turn it on to exercise the error streak and reconcile paths).
- Shorts (phase 10, owner 11/18): Coinbase futures only, spot stays long only. `python3 -m oca_trader.shorts scan`
  analyzes every coin that has a Coinbase futures contract (CIP's own SHORT WATCH coins are mostly small coins
  without one); `cycle` trades the SHORT WATCH plans on the virtual futures broker. Stops must sit at most half the
  way to the liquidation estimate.
- With every condition off (tests/test_trader.py PAPER_COMPAT) the virtual broker fills exactly like open_crypto's
  paper broker, and open_crypto's trader tests pass unchanged on it.
