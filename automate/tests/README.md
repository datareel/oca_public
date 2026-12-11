# tests

The oca_public test runner and the shell tests. Every run uses a new scratch OCA_DATA that is removed at the end;
the runner refuses to start if OCA_DATA points anywhere else.

| | |
|---|---|
| Status | being built |
| Language | bash |
| Runs from | by hand, before every merge to master |
| Writes | a temp folder only |

## Files

| File | What it is for |
|---|---|
| run_tests.sh | runs every `python/*/tests` suite, the `test_*.sh` shell tests and readme_check |
| test_flags.sh | the bash flag gates and the upload gate agree with python on a scratch root |
| test_oca_run.sh | oca_run.sh: main-root refusal, a dev-core run, logs, stamps, the lock, unknown jobs; the managers' main-root refusal; the crontab block runs only ensure lines; a missing production root is refused by oca_run.sh and ensure (nothing created) |
| run_oca_keys_tests.sh | the key store's parity: oca_prod's own `oca_keys` end to end test (oca_prod/automate/tests/run_oca_keys_cli_tests.sh, its made-up cloud CLIs) on the Python twin `python3 -m oca_keys` (`--prod DIR`: another oca_prod tree) |
| test_oca_keys.sh | oca_keys.sh with a stand-in drsecrets.sh: groups passed through, a DEV core drops the Coinbase trading key, no setup = ERROR line and no plain-text fallback |
| test_drsecrets_agent_fds.sh | drsecrets.sh starts the upload ssh-agent with none of the caller's open files, so a job's run lock (oca_run.sh fd 9) is free once the job ends (oca_prod 11/22 reboot case; the same test as oca_prod's) |
| test_set_vars.sh | set_vars.sh defaults, presets, the OCA_DATA / OCAdata pairing, make_oca_dirs.sh dry run |

## Build and test

    automate/tests/run_tests.sh
    automate/tests/run_tests.sh oca_common
