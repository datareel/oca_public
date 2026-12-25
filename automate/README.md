# automate

Scripts that cron and the operator run. Cron runs only the process managers' `ensure` (OSA's design, owner 11/18); each
manager starts its jobs itself through oca_run.sh on a core's data root (the dev core until the owner switches OCA over: the
main ~/oca_data is the live open_crypto's). The DEV crontab block is a file only: the owner installs it.

| | |
|---|---|
| Status | being built |
| Language | bash |
| Runs from | by hand, or cron once the owner installs oca_public_dev.crontab |

## Files

| File | What it is for |
|---|---|
| count_lines.py | lines of code by language (git-tracked files, no generated files unless --all; --by-dir, --json) |
| oca_cip_manager.sh | the CIP manager: CIP every 15 min + its feed and cone, the nightly validation, cone score, regression and cone fits |
| oca_data_flags.sh | the data and website flags, bash side: oca_prod's shared tool (oca_data_gate, oca_site_gate, oca_site_log), identical in both repos |
| oca_hold_manager.sh | the hold manager, --model tam (hourly at :10) or fam (every 4 hours at :20) |
| oca_manager_env.sh | sourced by the manager wrappers: --core, the core's environment, the main-root guard |
| oca_news_manager.sh | the news manager: news and the process check every 15 min |
| oca_trader_manager.sh | the trader manager (coinbase/virtual): a cycle a minute with today's plan, shorts when enabled, the 23:55 flatten |
| oca_public_dev.crontab | the DEV crontab block: only the managers' ensure lines (its own markers, --core dev, virtual only); never installed by a script |
| oca_upload.sh | upload a folder to the website only when website/<site>.updaters names oca_public; dry run unless --go |
| oca_run.sh | the job runner the managers call: core env, main-root guard, one run per job (flock), logs, good-run stamps |
| oca_pl_report.py | the daily P/L report by core and book (12/21/2026; oca_prod's twin, a42f80b): every core's CIP, shorts and winter books realized net of fees for the day and since 12/08 (winter per setup), TAM/FAM holds marked; var/oca_pl_report/<day>.md + latest.md (oca_run.sh pl_report, the CIP manager's 23:59 job); --send needs oca_prod's alert sender |
| oca_osa_news.sh | OSA's news database as an input (oca_run.sh osa_news, oca_prod's twin): osa_prod's `automate/osa_news.sh feed` read only with OCA's own cursor, the new items for the crypto-linked listings into var/oca_osa_news/items/ (OCA_OSA_REPO) |
| oca_agent_gemini.py | the Gemini plug-in of the AI agent cores (backend command, reply file; oca_prod's same program): one Gemini API request with no tools, the decision file, the run's cost on stdout; GEMINI_API_KEY from the secrets database record oca/gemini/ai/trader, header only (a gemini core) |
| oca_settings_gui.sh | the settings window on a core's trade_settings.json (--core dev); refuses the main root like the managers |
| oca_cockpit_gui.sh | the OCA cockpit (Tk, python/oca_monitor): every account and trader of production and each dev core; --dump |
| oca_trader_flow_gui.sh | the trader flow (Tk): one trader's day, one lane per coin, replay; --dump |
| oca_trades_gui.sh | the trades window (Tk): positions, round trips, days, what works; --dump |
| oca_models_gui.sh | the models window (Tk): every model output as tables, --tab NAME; --dump |
| oca_manual_trade_gui.sh | the manual trade window (Tk), virtual accounts only (--core dev) |
| oca_journal_gui.sh | the trading journal (Tk): trades, fills, lessons, refusals, missed wins, loss reviews; --dump |
| oca_picks_gui.sh | the CIP picks (Tk): plan, the trader's verdict, headlines; --dump |
| oca_learn_gui.sh | the news learning (Tk): the 15% movers and whether the news saw them; --dump |
| oca_launcher.sh | the OCA apps launcher (Tk): one tile per oca_public window; --list / --check need no display |
| oca_launcher.example.ini | the launcher's apps (copied to ~/.config/oca/oca_launcher.ini on the first run) |
| oca_desktop_files.sh | GNOME menu entries and task bar icons of the Tk windows and the launcher; dry run unless --install / --remove |
| oca_keys.sh | SOURCED by oca_run.sh: the job's API keys from the EPDB secrets database (drsecrets.sh groups; master key on the workstation, an encrypted node key on the backup nodes), no plain-text fallback; DEV cores never keep COINBASE_TRADE_* |
| drsecrets.sh | osa_public's drsecrets.sh with the OCA map (coinbase, crypto-news, coingecko, coinmarketcap, freecryptoapi, gemini, upload; the trade key is oca_prod's only; a fresh session keyring when the inherited one is revoked): unlock/lock/status/check/groups, keygen-kms |
| make_source_release.sh | the source archives of one release (oca_public-<version>.tar.gz and .zip with .sha256 and SHA256SUMS) from a commit with git archive; runs public_release_check.sh first, refuses binaries; dry run unless --go (docs/RELEASING.md) |
| oca_llms_full.py | writes llms-full.txt from both AGENTS.md files and the guides llms.txt links; --check says whether it is current |
| public_release_check.sh | the last check before this repo or a release of it is published: every tracked file (this repo's own and the oca_prod/ copy) for the private name list, key material and binaries; read only |
| readme_check.sh | checks that every directory's README.md names every file and subdirectory (docs/README_FORMAT.md) |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | the test runner and the shell tests |
