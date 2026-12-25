# tests

oca_trader tests. No network: product facts are stubbed and every bar is made up.

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| pytest_compat.py | enough of pytest (raises, approx, fixtures, parametrize, tmp_path, monkeypatch) to run open_crypto's tests under unittest |
| test_shorts.py | futures math and contract choice, short plans, the virtual futures broker (fills, liquidation, funding, rejects), the short trader day, its learning and journal feeds |
| test_peak_layer.py | peak_overlays: refused layers and keys, the layers over the regime overlay, never live, peak / shoulder / off_peak / weekend, the market profile's activity |
| test_similar.py | similar setups: features, the 75% match, history from past ledgers and validation records, summaries |
| test_trader.py | open_crypto's trader tests on the virtual broker with the PAPER_COMPAT model, plus the DEV virtual-only gate; a broker reject refuses the coin for the day (no kill switch), an infra error still counts |
| test_profit_fixes.py | the 12/08 profit fixes and early signals: the new settings keys and checks, single_entry, min_net_reward_risk, stop_on_close with its backstop, the early-signal reads (flow, BTC 4h, ET window, unlocks) |
| test_sim_findings.py | the 12/23 simulator night's fixes: btc_crash_cancel (act cancels the working buy, record notes once, no read on stale or short bars), news_exit (a hack headline sells the held coin once; weaker headlines, off, record), bars_fallback (no second download once the providers are down, the budget, a stale cache) |
| test_virtual.py | each fill-model condition, Coinbase rejects, product steps, repeatable API failures |
| test_loss_review.py | both books reviewed (fills, fall-back hour times, the trend at the entry decision, technicals, BTC move, causes), news from the enriched store (products, tone, weight), final losses not rewritten, --force adds a newer line, windows still open, candle shapes and cause words |
| test_manual.py | manual tickets: refused, buy ladder with bracket exits resized on fills, change (also after a fill), cancel, sells of manual coins only, kill switch, the watched stop, day tickets, the trader keeping out |
| test_regression_override.py | the CIP corrections in the trader only when turned on: off by default (no file, torn, apply false), on, strength, a frozen fit, an old fit |
| test_entry_gates.py | the downtrend gate flags only the fall, no call without bars, setting check + live default, the study counts flagged trades; the backtest flags at the entry decision |
| test_human.py | the human controls file (today only, cleaned, size factor bounds, torn = keep the last good) and the command checks (unknown, unreadable, expired) |
| test_hold_trader.py | the hold trader follows a plan (buy, add, sell point, close), idempotent runs, small moves wait, the kill switch holds buys |
| test_settings_store.py | catalog covers every field with group + help, text parsing, the window model save / backup / history / restore, stale-file and check refusals, block needs confirmation, impact words |
