# oca_trader

The OCA CIP trader in C++: reads the day trade top 10 (cip_daytrade_top10.csv), refreshes the 5 minute reads,
places limit buys inside each coin's peak hours, bracket exits for what it holds, moves the stop to break-even,
and flattens at 23:55 ET; AGBRF sizes the risk from an earnings goal; the kill switch stops new orders. The twin
of oca_public's python/oca_trader: the ledger lines and the virtual account file are byte-equal to the Python's on
the same market (automate/tests/trader_parity.py).

| | |
|---|---|
| Status | step 4: built and parity-tested in virtual mode; paper wired (the same fill model fed with the live Coinbase book); live broker built (11/20, coinbase_broker.h): `--mode live_preview` runs the trader on the real account sending every order to Coinbase's order preview (nothing placed); `--mode live` places real orders only with the live switch at live (`oca_trader live-switch`, typed confirm; trade_settings.h), OCA_COINBASE_LIVE=1 and a production core with no AI agent, with the live limits and the per-minute throttle (order_throttle.h); `check` / `status --mode live` are read-only and need the switch at preview; `oca_trader halt` turns it off; not run by cron |
| Language | C++17 |
| Builds | `oca_trader` -> cpp/bin/oca_trader, `oca_shorts` -> cpp/bin/oca_shorts |
| Runs from | by hand (the trader manager comes with step 5) |
| Reads | the plan CSV, `$OCA_DATA/trading/trade_settings.json`, `trading/KILL_live` (live and live_preview units: automate/kill_all_oca.sh), 5 minute Coinbase bars (bar cache), Coinbase product facts, the live book (paper), the Coinbase account read-only (live check / status, the trade key) |
| Writes | `$OCA_DATA/trading/coinbase/<mode>/<day>.jsonl` (ledger), `.../account.json` (virtual / paper account), `trading/KILL`, `trading/trader.lock`; `report` also writes the admin page's snapshot `$OCAproc/admin/oca_trader/trader_status.json` (open_crypto keys, no secrets) |
| Development version | oca_public python/oca_trader (trader, virtual, planner, strategy, risk, agbrf, ledger, settings) |

## Files

| File | What it is for |
|---|---|
| agbrf.h | AGBRF: goal periods, the history from past ledgers, today's risk per trade and the stop reasons |
| broker.h | the Broker interface the trader uses (virtual and live Coinbase brokers) and BrokerError (reject / rate / infra / auth) |
| coinbase_live.h | the live Coinbase account, READ ONLY: GET requests only (key permissions, balances, open orders, products, futures balance and positions); a Transfer key is refused |
| coinbase_broker.h | the live Coinbase broker: LIMIT / BRACKET / MARKET orders on the account's products (USDC), increments, minimums, ids in orders.json, never sells coins the trader or a manual ticket did not buy, a BUY with no price for the order cap refused, preview mode (orders/preview, nothing placed) |
| coinbase_broker_test.cpp | the live broker against a fake Coinbase: permissions, ids, increments, bodies, fills, cancels, error classes, own-coins rule, preview |
| order_throttle.h | the live broker's per-minute throttle: every real order (closes too) counted in <mode dir>/order_times.txt under an flock; past live_max_orders_per_minute in 60 s the next one is refused (THROTTLED) |
| live_safeguards_test.cpp | the live switch (off by default, levels, the mode gate) and the throttle, on a scratch folder |
| trader_safety_test.cpp | the 11/21 review's real money items against a fake Coinbase: a timed-out place kept as place_unknown and adopted (or final after 15 min), the per-order cap under the position cap, the live_* ceilings, an orders.json write error, manual live buys under the live limits |
| entry_gates.h | entry gates measured before they act: downtrend (under VWAP + EMA20, SAR down) and regime (the market regime file says bear: no new longs) = a `gate_flag` ledger line in record mode (default; block only with the owner's OK; settings downtrend_gate, regime_gate; live keeps record); news_exits: the breaking.json hack / delisting / insolvency headlines (bearish, weight 3) naming a held coin (news_exit, default act: sold at the market, a news_exit ledger line) |
| entry_gates_test.cpp | the downtrend gate and the market character (bot / panic / fomo / normal, the Market_Character read) on every bar window of a CANDLE file (automate/tests/entry_gates_parity.py) |
| early_signals.h | the 12/08 early-signals gates (settings chase_gate, flow_gate, btc_gate, unlock_gate: off by default, record or block): no long after a 10% day or a 3x-volume hour without buyers, a long needs buyers 60%+ of prints and a bid-heavy book, no long after BTC -3% in 4h or inside no_long_start..no_long_end ET, no long near a token unlock in etc/oca_unlocks.json; btc_crash (btc_crash_cancel, default act: BTC btc_crash_pct 2% under its btc_crash_min 60 minute high cancels the working buys and places none) |
| bars_fallback.h | a real trader cycle's 5 minute bars when the providers are down (the 12/23 simulator night): bars_net_budget_sec (30) of downloads a cycle, no second try after a failed download, then market_follow's cache var/oca_market/candles/FIVE_MINUTE (newest bar 30 min old at most) |
| sim_findings_test.cpp | the 12/23 simulator night's trader fixes on the virtual broker: btc_crash_cancel, news_exit, bars_fallback.h, the new settings' checks (oca_public test_sim_findings.py) |
| early_signals_test.cpp | early_signals.h's reads on a scratch folder (order flow window, volume, BTC 4h, ET window, unlocks) |
| futures.h | Coinbase US futures: the FUTURE records, contract choice, margin, liquidation, funding, the virtual futures broker |
| ledger.h | the day's JSONL ledger and its fold into the day state (orders, holdings, modes, stops, P&L) |
| loss_review.h | the daily loss review of both books: fills, plan, 5 min technicals, candles, hourly setups, BTC move, regime, news, after-exit, causes; trading/coinbase/<book>/losses/<day>.jsonl + .md (internal only) |
| oca_shorts.cpp | the short side: scan (CIP on every futures coin), cycle, flatten, status; --replay for tests |
| oca_loss_review.cpp | the loss review command: --day, --mode, --force; --replay for tests |
| hold_trader.h | the TAM / FAM hold trader (oca_public hold_trader.py's twin): each model's plan book followed on its own virtual account (trading/coinbase/virtual_<model>/, hold_book.json); `oca_trader hold --model tam|fam` after each model run |
| human.h | human controls (oca_public human.py's twin): today's controls (pause entries, block a coin, size factor) and commands (cancel buys, sell now, cancel an order, raise a stop) in <mode>/human/, read every cycle (trader.h) |
| regression_apply.h | the CIP regression corrections applied to the plan rows only when the owner turned them on (db/regression/cip/human.json: apply, strength, freeze; oca_public oca_regression/human.py's twin) |
| manual.h | manual trades (oca_public manual.py's twin): a person's tickets in <mode>/manual/tickets (buy ladders with stop and targets, sells of manual coins, changes, cancels), worked after every cycle; manual.jsonl + status.json; the trader keeps out of a manual coin |
| oca_trader.cpp | the command line: check, cycle, flatten, status, goal, kill, unkill, reset-virtual, manual, manual-status, hold; --replay for tests |
| peak_layer.h | which peak_overlays layer a pass takes: the market profile's peak hours (screeners/cip/reports/cip_peak_hours.csv, activity 1.2 or more) = peak, the hour before or after = shoulder, else off_peak; weekend on Saturday and Sunday ET when set |
| planner.h | reads, entry / exit modes, the universe gates, sizes, order intents, entry checks, the kill switch |
| shorts.h | the short trader: plans from SHORT WATCH candidates, SELL_STOP entries, bracket exits, the flatten |
| similar.h | similar setups before each entry (owner 11/23): the setup's features (score band, Collapse_Risk, Entry_Style, trends, regime, time block) against every past closed trade of the mode's ledgers and every entered validation record; a similar_setups ledger line per coin and day; the conditions score on the same line (regime, Fear & Greed, market character, breaking news, similar setups; size_factor, recorded only); similar_gate record / block / off, similar_min_n |
| similar_test.cpp | similar.h's history and summaries as JSON lines (automate/tests/similar_parity.py) |
| trade_settings.h | the settings (the same keys; paper_cash read as virtual_cash), the regime overlays (trade_settings_<state>.json next to the file: risk and short keys only, never live; the trader ledger gets a settings_overlay line when it changes), max_losses_per_day, paths, and the production mode gate; peak_overlays (11/25, OSA's session overlays; oca_public settings.py / peak_layer.py are the twin, trader_parity.py --peak-hours): layers peak / shoulder / off_peak / weekend of risk keys, with_peak_layer, never live |
| trader.h | the cycle, flatten, trip, exits, entries, the plan reader (pandas read_csv types); the peak layer laid over the settings at the start of each pass (a peak_layer ledger line when it changes) |
| virtual_broker.h | the virtual broker: the fill model, the placement refusals (Coinbase product rules), the account file |

## Build and test

    cmake --build cpp/build --target oca_trader
    automate/tests/trader_parity.py --public <oca_public>/python --replay <bars + products> --plan <plan CSV> --dir <scratch> [--settings JSON]

## Notes

- Modes: paper and live only for the production core (OCA_CORE empty); live_preview needs the live switch at preview, live needs it at live and
  OCA_COINBASE_LIVE=1 and a production core with no AI agent (docs/LIVE_TRADING.md).
- Parity 11/18: three settings scenarios over a recorded day (216 cycles each, 06:00 to 23:55 ET, five coins):
  entries, partial and touch fills, simulated API failures, exits, a break-even stop, the flatten; every ledger
  line and the account file byte-equal after every cycle.
- Futures shorts (oca_shorts): the virtual futures broker only; ledger trading/coinbase/virtual_futures/<day>.jsonl.
  Parity 11/18: 216 cycles of a recorded day on six Coinbase perps (entries, exits, closes, the flatten) byte-equal
  to oca_public's shorts.py (automate/tests/shorts_parity.py). Two deliberate differences: the C++ walks the
  products in sorted order (Python iterates a set) and picks dated contracts by the trader's clock (Python: wall time).
