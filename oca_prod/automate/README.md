# automate

The scripts cron and the operator run. Each script gets a row here when it is added. Nothing runs by cron yet: personal installs the block with automate/oca_prod_install.sh when he switches OCA over.

| | |
|---|---|
| Status | step 5: the job runner and the crontab block (not installed) |
| Language | bash |

## Files

| File | What it is for |
|---|---|
| count_lines.py | lines of code by language (git-tracked files, no vendored 3plibs or generated files unless --all; --by-dir, --json) |
| oca_cip_manager.sh | the CIP process manager (cpp/bin/oca_cip_manager): CIP chains every 15 min, the daily jobs |
| oca_data_flags.sh | the data and website flags: who runs the primary download, writes each oca_data folder, updates each site |
| oca_desktop_files.sh | GNOME menu entries and task bar icons of the C++ OCA windows and the launcher (~/.local/share/applications/oca_*.desktop, the oca icon); dry run unless --install / --remove |
| oca_hold_manager.sh | the TAM / FAM process manager (cpp/bin/oca_hold_manager --model tam or fam) |
| oca_news_manager.sh | the news process manager (cpp/bin/oca_news_manager): crypto news and the process check every 15 min |
| oca_osa_news.sh | OSA's news database as an OCA news input (12/02): runs osa_prod automate/osa_news.sh feed read only with OCA's own cursor, appends the new items under var/oca_osa_news (through oca_run.sh osa_news) |
| drsecrets.sh | the encrypted secrets database (EPDB) loader, oca_public's copy (same body; the OCA groups coinbase, coinbase-trade, crypto-news, coingecko, upload) |
| oca_alert_push.sh | one Pushover alert to the owner's phone (osa_prod's osa_alert_push.sh; EPDB record alerts/pushover_oca, OCA's own app, else OSA's alerts/pushover); oca_run.sh sends a live unit's fills, kill switch trips, broker errors and rejects |
| oca_alert_mail.sh | one alert email (or `--sms`, a 140 character text) through msmtp (osa_prod's osa_alert_mail.sh twin): ~/.config/oca/alerts.env OCA_ALERT_EMAIL / OCA_ALERT_SMS / OCA_ALERT_MSMTP_ACCOUNT, else OSA's address and the "osa" msmtp account; SMS only when OCA_ALERT_SMS is set |
| oca_config_sync.sh | the manual config sync to the other drtrade node (diff, or sync --run): the files in oca_config_sync.manifest that the DRCM rsync and the database replication do not copy; runs osa_prod's cpp/bin/osa_config_sync with OCA's manifest, prints paths/sizes/md5s only, backs up what it replaces |
| oca_config_sync.manifest | what oca_config_sync.sh mirrors: the EPDB pair and upload key, the ~/.config/oca key files and alerts.env, the learned fits in oca_data/var (regression corrections, cone forecast models); node-specific never lines |
| oca_alert_pass.sh | msmtp's passwordeval for the alert mail: the Gmail app password of EPDB record alerts/gmail on stdout, for msmtp only (open_stock's osa_alert_pass.sh, retired with that repo) |
| oca_agent_gemini.py | the Gemini plug-in of the AI agent cores (backend command, reply file): one Gemini API request with no tools (the prompt, the context and the inputs/ in, the JSON decision out to the decision file), the run's cost on stdout; GEMINI_API_KEY from the secrets database record oca/gemini/ai/trader, header only (the gemini_ai_trader core) |
| oca_pl_report.py | the daily P/L report by core and book (12/21/2026): every core's CIP, shorts and winter books realized net of fees for the day and since 12/08 (winter per setup), TAM/FAM holds marked; var/oca_pl_report/<day>.md + latest.md; --send mails and pushes it (oca_alert.sh --no-sms); the CIP manager's 23:59 pl_report job, production root only |
| oca_alert.sh | one alert on every configured channel: email, short text, phone push (the managers' and oca_alert_watch's sender) |
| oca_archive.sh | gzip the week-old run history (archive/history), delete job logs older than two weeks; dry run unless --apply (the cip manager's daily 01:10 archive job) |
| oca_banner.sh | the site's news and maintenance banners (cpp/bin/oca_banner on all_crypto/oca_banner.json), uploaded after a change |
| oca_repl_promote.sh | the OCA takeover step on the standby: stop the replication copy hub (by its status pid) and hold its lock, copy each replicated day that differs into $OCA_DATA/db (old day kept in oodb_promote_backup, every day checked by its export), mark PROMOTED; dry run unless --apply |
| oca_db_rebuild.sh | rebuild database days from their text exports after a format change (moves the old day to oodb_rebuild_backup, imports, checks, the new export must be byte-equal); dry run unless --apply |
| oca_build.sh | build cpp/ into cpp/build-stage, then rename each changed program into cpp/bin (never overwrites a running binary); --dry-run |
| oca_core.sh | add, take out or bring back a core with no restart: list, add NAME [--hold], remove NAME (edits $OCA_DATA/etc/oca_managers.list; the supervisor follows within a minute); dry run unless --apply (docs/NO_RESTART.md) |
| oca_cutover.sh | switch the site from open_crypto to oca_prod: open_crypto's cron block out (saved), uploads + site flags on, managers restarted; --undo; dry run unless --apply |
| oca_keys.sh | SOURCED: loads a job's key groups from the database into its environment; no plain-text fallback; non-production cores never keep COINBASE_TRADE_* |
| oca_launcher.example.cfg | the launcher's apps (copied to ~/.config/oca/oca_prod_launcher.cfg on the first run) |
| oca_llms_full.py | writes llms-full.txt from AGENTS.md and the docs/ai guides; --check says whether it is current |
| oca_launcher.sh | starts cpp/bin/oca_launcher, the tile window that starts every C++ OCA window (--list / --check need no display) |
| oca_live_check.sh | the read-only live Coinbase check (oca_trader check / status --mode live) with the trade key from the database |
| kill_all_oca.sh | the master kill switch for LIVE trading only: turns the live switch off (trading/live_switch.json) and writes trading/KILL_live (no broker call), which the live and live_preview units and the live test order honor; --status, --unkill (virtual and paper keep trading); `oca_trader halt` does the same |
| oca_move_root.sh | give the live root the ~/oca_data name: stop all OCA managers (PROD + DEV), keep the old folder, move, leave a link, reinstall the crontab block, start; dry run unless --apply |
| oca_prod.crontab | the production crontab block: the production CIP manager's ensure line behind the DRCM node gate (${DRTRADE_GATE}; 12/04: the only manager line, it supervises the rest) and the ungated hourly standby readiness check; install steps inside |
| oca_managers.list | the template of the managers list ($OCA_DATA/etc/oca_managers.list is the live one once oca_core.sh made it): the managers the production CIP manager keeps running (every other core's and the production trader, live_preview, TAM, FAM, news): one wrapper + arguments per line; oca_ha.sh stops / starts them too |
| oca_supervise.sh | run once a minute by the production CIP manager: one node gate check, then `ensure` for each line of the managers list, `start` for a new line and `stop` for a line taken out (12/23: cores with no restart; log logs/oca_supervise.log; off: etc/oca_supervise.off, read every minute) |
| oca_standby_check.sh | the hourly readiness check of the DRCM pair (both nodes; role from DRCM): could the standby take OCA over now. cpp/bin, oca_prod HEAD, the /etc/drcm OCA files, the crons and the config sync manifest's files against the other node; synced data at most 15 min behind; the takeover needs (failover crontab, cm.cfg resource, drsecrets, copy hub); the active node's managers; drcm folders, cm_stat, ssh through the sync gate, ~/.msmtprc. Each FAIL alerted once per 6 h, a full report daily |
| oca_ha.sh | the DRCM cluster resource's stop / start / status of every OCA production manager (primary standby, standby-node failback) |
| oca_prod_install.sh | sets up a data root (flag templates, never overwriting) and merges or removes the crontab block; dry run unless --apply |
| oca_restart_managers.sh | restart the five managers of a data root (stop + start each); since 12/23 a manager starts itself into a new build, so this is only for a stuck manager; dry run unless --apply |
| oca_set_trade_key.sh | the Coinbase trade key into the EPDB record coinbase/trade at hidden prompts, then the read-only check with Coinbase; dry run unless --apply |
| oca_set_push_key.sh | OCA's own Pushover app into the EPDB record alerts/pushover_oca at hidden prompts (user key, app token; dry run unless --apply), then one test push |
| oca_test_order.sh | one small real Coinbase order far under the market, read back and cancelled (proves the live path); dry run unless --apply |
| oca_upload.sh | the website uploads (open_crypto's rsync over ssh with retries, pause file, refusal hold, one shared connection); oca_run.sh calls it after cip, tam, fam, trader_cycle (every 15 min), flatten, validate (public site) and check (the admin page's process check, internal site); only with OCA_UPLOAD=1 and website/public.updaters naming oca_prod, else logged as "would upload" |
| oca_run.sh | the one entry point for every job the managers start (flock, logs, the good-run stamps) |
| oca_trader_manager.sh | the trader process manager (cpp/bin/oca_trader_manager --api coinbase --mode virtual or paper) |
| readme_check.sh | every directory has a README.md whose tables name every file and subdirectory (docs/README_FORMAT.md) |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | parity and integration tests (apis_parity.py) |
