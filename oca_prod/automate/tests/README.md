# tests

Parity and integration tests the operator runs by hand. They write only under the folder they are given, never
`$OCA_DATA`.

| | |
|---|---|
| Status | step 2 |
| Language | Python 3 (test harness only: it runs oca_public's code next to the C++ programs) |

## Files

| File | What it is for |
|---|---|
| cip_parity.py | cpp/bin/oca_cip_parity against oca_public's indicators, day bars and peak profile on CANDLE files |
| cip_run_parity.py | a whole CIP run, cpp/bin/oca_cip_run --replay against oca_public's pipeline on one recorded market, file by file |
| cone_parity.py | oca_cone against oca_public's oca_cone on a synthetic market: forecast_model.json, backtest, cones, the Forecast DB feed and scores |
| cores_parity.py | oca_cores against oca_public's core registry on twin roots: output, files, refusals, the promotion window, the mode gate, the core.json agent block checks (every key, live_ok) |
| agent_feedback_test.py | the 11/25 parts of cpp/bin/oca_cores agent with a stand-in claude: the today list, the report card / shared lessons / news per product inputs, lessons checked and shared, nightly_tune (outside the windows, once a day) and guarded self-tuning (flag, ranges, the file in use, backups, log); `--public <oca_public python/>` runs the same checks on oca_public's agent.py |
| agent_shorts_test.py | the 12/09 AI shorts in cpp/bin/oca_cores agent (and, with --public, the same runs of oca_public's agent, records and contexts equal): ai_shorts off (a short left out, side both refused), short_products and short_book in the context, shorts and covers kept, bad shorts left out with notes, closed AI shorts written once as shared outcomes, ai_shorts never self-tuned |
| agent_policy_test.py | the 11/27 parts of cpp/bin/oca_cores agent with a stand-in claude: windows with their own interval and the due slack, the policy prompt and context (policy, account, settings, caps as limits), a plan's policy merged into agent/policy.json with a dated history, entry dollars, plan settings through the self-tune (agent_self_tune_any.on: any setting, never live_ or the simulated fills), closed trades written once as shared outcomes, today's trades in feedback.json, the nightly review rewriting the policy; the TAM / FAM hold_plan (the hold policy and its caps, the core's plan book, plan ids kept or closed) and, with --replay, the hold trader buying the AI dollars, selling at the AI's stop, no buy again on that plan, the closed hold as a shared outcome; a setting value the trader cannot load refused (oca_trader settings-check) |
| agent_gemini_test.py | automate/oca_agent_gemini.py and oca_cores agent (backend command) against a stand-in Gemini API: the request, the key in the header only, the decision, the cost line, no key / HTTP error / not JSON |
| agent_parity.py | cpp/bin/oca_cores agent against oca_public's oca_cores.agent with stand-ins for claude and another AI's CLI: the context, the decision, decisions.jsonl, runs.log, costs.jsonl, inputs/ and the ai_trader plan rows equal over 34 cases (pick_review: good, windows, schema, not listed, bad keep, no decision, failed run, off, no picks; trade_plan: entries left out, side, kill switch, cost cap, due, command backend file and stdout, failed run; 11/25: the report card / shared lessons / news per product inputs, lessons shared, the today list (txt and json), nightly_tune outside the windows, self-tuning off and on (settings files, backups, self_tune.jsonl), once a day, wrong schema, a review core) |
| feeds_parity.py | oca_feed journal / settings / realtime and the shorts learn feed against oca_public's feeds on one data root, and their DB import; --losses adds a loss review file to the journal (LossReview, class 144) |
| gui_start_test.sh | the OCA windows with no window: built, --dump on an empty root, oca_launcher --check / --list on the example, oca_desktop_files.sh dry run and a scratch install (desktop-file-validate) |
| hold_parity.py | cpp/bin/oca_hold tam or fam --replay against oca_public's TAM or FAM (--model), run after run (live or the synthetic hold market): data files and pages (--no-pages skips the pages) |
| managers_parity.py | the C++ managers' schedules (plan) against oca_public's managers on a fake clock, across the DST changes |
| model_settings_parity.py | the live model settings files (cpp/bin/model_settings_test, oca_ops check) against oca_public's model_settings.load and process check: good, partial, flagged and refused files, the problems file, recovery |
| settings_store_parity.py | the settings window's store (cpp/bin/settings_store_test) against oca_public's settings_store and settings_files: checks word for word, saves (file, record, backup), restore, the embedded catalog up to date |
| similar_parity.py | cpp/bin/similar_test against oca_public's oca_trader.similar: history and setup summaries line for line, on a synthetic folder and production's ledgers (read only) |
| run_oca_supervise_tests.sh | automate/oca_supervise.sh with stand-in wrappers: list order, comments, node gate refusal, off file, log only when an ensure prints, non-wrapper lines skipped; oca_ha.sh lists the cron CIP manager plus the list; the repo crontab keeps one manager line and every active list line is supervised |
| realtime_incremental_test.sh | oca_feed realtime's incremental products scan (review 12/04) writes the same realtime feed as a full scan: a products day fed in pieces to a full root (OCA_TEST_FULL_BIN = the master build as the reference) and an incremental root, byte equal after every run; a damaged scan state and a removed feed file fall back to a full scan |
| set_vars_env_test.sh | bash/env/set_vars.sh reads $OCA_DATA/etc/oca.env with bash only (review 12/04): the same variables as the sed version it replaced (export, spaces, tabs, quotes, '=' in a value, bad names, no final newline); a value like -n is kept (the sed version lost it) |
| scoreboard_parity.py | cpp/bin/oca_cores scoreboard against oca_public's oca_cores.scoreboard: synthetic cores (two AI cores with costs.jsonl: AI cost, net after it, the auto-kill and its agent/KILL), an empty root and production's files (copied), scoreboard.json and the summary byte for byte |
| site_export_parity.py | cpp/bin/oca_cores site against oca_public's oca_cores.site_export (the ocacore.com file): oca_public's test fixture (open position, long non-ASCII AI reason, killed core, FAM hold plans, the owner's core left out), a later clock, an etc/ocacore_site.json list and with --data a real main root (read only); the files and summary lines byte for byte |
| news_parity.py | oca_news_fetch against oca_public's news stack on recorded answers (live once with --record) and made-up keyed answers |
| patterns_parity.py | oca_patterns study against oca_public's pattern study and patterns feed on synthetic hourly bars |
| regression_parity.py | oca_regression against oca_public's regression on made-up validation records: corrections.json, findings, backtest, show |
| regime_parity.py | cpp/bin/oca_regime --replay against oca_public's regime.refresh on recorded BTC bars, futures and slow values: carry-over, configs, short history |
| shorts_parity.py | cpp/bin/oca_shorts --replay against oca_public's short trader, cycle by cycle |
| manual_parity.py | the manual tickets (manual.h) and human controls (human.h) against oca_public's manual.py / human.py inside the trader's replay: tickets, a change, a cancel, refusals, the watched stop dropped in at their times (manual_tickets.json); trader ledger, account, manual ledger and status.json byte for byte |
| monitor_parity.py | every C++ view window's --dump (cockpit, trader flow, trades, models, journal, picks, learn) against oca_public's Tk twin, on its test root and with --live on a real root (read only) |
| hold_trader_parity.py | the TAM / FAM hold trader (oca_trader hold --replay) against oca_public's hold_trader.py over a changing plan book: account, hold_book.json, ledger, summary byte for byte |
| human_controls.json | the human controls and commands manual_parity.py drops in (with human_settings.json): size factor, block, cancel an order, raise a stop twice, pause, cancel all buys, sell now, expired / unknown commands, a torn controls file |
| regression_override.json | the regression override files manual_parity.py drops in (root: paths): on, strength, a frozen fit, an old fit, a torn file, off |
| human_settings.json | the trade settings of the human controls replay (aggressive, no API failures) |
| manual_tickets.json | the tickets manual_parity.py drops in (ICNT, ZORA, VVV, PROS on the 11/18 replay) |
| winter_parity.py | cpp/bin/oca_winter against oca_public's python3 -m oca_winter on a made-up data root, cycle by cycle, the book byte for byte: the trend short, flush long (OI filter), funding short, max_open, stale bars, stops and hold time; the AI shorts (fill at the sell price, a gap over it, not reached, no perpetual, moved stop / target, cover, target, hold_hours, KILL, the policy size cap, ai_shorts off) |
| trader_parity.py | cpp/bin/oca_trader --replay against oca_public's trader, cycle by cycle: ledger, account file, summary; `--peak-hours CSV` puts a market profile in both data folders for settings with peak_overlays; `--plan-at 'TIME=CSV'` switches the plan file (a newer AI trade plan: the reprice) |
| trade_prints_parity.py | cpp/bin/trade_prints_test against oca_public's oca_market.trade_prints: made-up cases and (--record) the last 100 trades of five coins, summary lines equal |
| validate_parity.py | oca_cip_validate against oca_public's CIP validation on synthetic days: the day CSVs and the learning databases |
| apis_parity.py | cpp/bin/oca_apis_test --replay against oca_public's providers on the same recorded vendor answers, byte for byte |
| banner_parity.py | cpp/bin/oca_banner against open_crypto's oca_banner.py: a sequence of commands at fixed times, files, output and exit codes |
| cdp_jwt_check.py | cpp/bin/cdp_jwt_test's Coinbase request JWT against PyJWT with throw-away keys (ES256, EdDSA, PEM-wrapped, key file) and the key refusals |
| run_oca_keys_trade_gate_tests.sh | oca_keys.sh's trade key gate with a stand-in drsecrets.sh and temp flags: kept only for oca_prod on the production core where flags/writers/trading names oca_prod (review 11/21 S7) |
| keys_fakes/ | made-up cloud CLIs (aws, gcloud, az, vault), a password command and an epdb_auth_tool stand-in for the oca_keys tests (it has its own README.md) |
| run_oca_keys_cli_tests.sh | `oca_keys` end to end on a scratch EPDB database (made-up values; skipped without epdb_auth_tool): init, set, check, source (the environment first, the trade key found but never handed to exec), the KMS / vault / command unlock through keys_fakes/, the smart card wiring; oca_public runs it on the Python twin |
| run_oca_live_switch_tests.sh | the live switch commands on a scratch folder (12/10/2026): off by default, the typed confirm, off without one, halt and kill_all_oca.sh turn it off and trip KILL_live, test-order refused while it is down, no key text in the switch log |
| test_drsecrets_agent_fds.sh | drsecrets.sh starts the upload ssh-agent with none of the caller's open files, so a job's run lock (oca_run.sh fd 9) is free once the job ends (11/22 reboot: the virtual trader_cycle lock stayed held by the agent) |
| test_oca_alert_senders.sh | oca_alert_mail.sh and oca_alert.sh with a stand-in msmtp and push: headers, no header injection, 140 character text, SMS off by default, OSA address fallback, exit codes |
| test_oca_alert_watch.sh | cpp/bin/oca_alert_watch on a scratch root: one alert per outage and change, a failed send retried, recovered messages, the news writer and news database checks, a stale process check |
| test_oca_hourly_report.sh | cpp/bin/oca_hourly_report on a scratch root with a stand-in sender: the push line, the email's trades, grouped refusals, validation and score bands, --no-sms, an unreadable status |
| db_writer_parity.py | oca_public's Python database writer (DataReel 7.5 beta 2 datareel module) against oca_prod's C++ writers on PROD's newest days: each side imports the export and the other side checks and reads it (byte-equal exports), a JSONL feed in two batches plus a rerun on both sides, the head repair after a crash |
| db_reader_parity.py | oca_public's Python database reader (DataReel 7.5 datareel module) against oca_prod's days: copies and rebuilds read back as their exports byte for byte, and reads during a write all whole commits |
| entry_gates_parity.py | cpp/bin/entry_gates_test against oca_public's entry_gates.downtrend on every bar window of recorded and made-up 5 minute bars |
| loss_review_parity.py | cpp/bin/oca_loss_review --replay against oca_public's loss review: synthetic and real-bar scenarios, not final / final / kept / forced runs, both books |
