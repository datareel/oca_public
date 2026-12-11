# tests

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| test_manager.py | CIP chain and daily jobs, failed chains, catch-up, trader cycles with today's plan, shorts, the flatten, paper/live refused, hold and news slots, DST nights, controls, hot reload; ensure leaves a manager stopped by hand stopped (also when stop found it not running), start clears the mark |
| test_job_env.py | the job environment allowlist (review 11/21): secrets that reached the manager never reach a job; OCA_ENV_KEEP adds names |
