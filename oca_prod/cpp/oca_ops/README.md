# oca_ops

The OCA process check of one data root (a core's): PASS / WARN / FAIL / INFO lines for each job's last good run
(against its period), the kill switch, the virtual and paper accounts, error lines in the last hour of logs and the
free disk. The twin of oca_public's python/oca_ops/check.py.

| | |
|---|---|
| Status | built (step 5); checks job stamps, manager heartbeats, kill switch, accounts, logs, disk; run by the news manager's check job once the crontab block is installed |
| Language | C++17 |
| Builds | `oca_ops` -> cpp/bin/oca_ops |
| Runs from | `automate/oca_run.sh check` (exit 0 pass, 1 warn, 2 fail) |
| Reads | `$OCAproc/<job>.last`, `$OCA_DATA/trading/`, `$OCAlogs/*.log` |
| Writes | `$OCAproc/oca_process_check.json`; the admin page's copy in open_crypto's format: `$OCAproc/admin/oca_process_checking/oca_process_check.json` and `oca_process_check_index.json` (last 96 runs) |
| Development version | oca_public python/oca_ops/check.py |

## Files

| File | What it is for |
|---|---|
| oca_ops.cpp | the checks and the JSON file |
| oca_alert_watch.cpp | the readiness and news database alerts after each process check (oca_run.sh check, production root): every FAIL line or a stale check, the news writer quiet 45 min, yesterday's news day not imported by 01:00 ET; one alert per outage and change (30 min apart), one recovered message (automate/oca_alert.sh); state $OCAproc/oca_alert_watch.json |
| oca_hourly_report.cpp | the hourly report (oca_run.sh hourly_report, news manager at :01, production root): the CIP virtual trader's P/L, trades, refusals, today's validation so far and the confidence (from a scratch root, so the live files change only at night); one-line push, detailed email (oca_alert.sh --no-sms) |
| oca_secrets_export.cpp | automate/drsecrets.sh's value step (the EPDB CSV listing -> export lines / check table), byte-equal to the inline Python it replaced, as OSA's osa_secrets_export (review 11/21 S12) |
| oca_repl_hub.cpp | the database replication (11/20): one DataReel 7.4 gxObjRepl node per host; the primary sends each changed day of every database in flags/replicate as its export, the copy imports it (through the DRLB 2.2 MUX on port 2073); 11/28: heartbeat Pump() every 30 s and backoff retries, so a dropped tunnel reconnects by itself; 12/23: a changed objrepl.conf opens the node again on it, no restart |
| test_oca_repl_hub.py | oca_repl_hub tests: listed databases only, exports equal on the copy, unchanged days not sent again, restart; reconnect after a tunnel drop with no new put, and backoff retries while it is down (11/28) |
| oca_banner.cpp | the site banner tool: maintenance / news / list / remove / clear (open_crypto's oca_banner.py file format) |
