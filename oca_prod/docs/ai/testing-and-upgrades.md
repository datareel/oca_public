# Testing and upgrades

Rules: [AGENTS.md](../../AGENTS.md) section 1. Reference: [../../automate/tests/README.md](../../automate/tests/README.md).

Every test points `OCA_DATA` at a scratch folder. None needs a key or the network unless its README row says so.

## 1. Unit tests (C++)

    for t in oca_selftest trader_safety_test coinbase_broker_test oca_apis_test oca_db_test cdp_jwt_test \
             entry_gates_test early_signals_test similar_test settings_store_test model_settings_test \
             trade_prints_test event_bus_test job_env_test supervise_test manager_alert_test sim_findings_test; do
        OCA_DATA=$(mktemp -d) cpp/bin/$t >/dev/null && echo "ok   $t" || echo "FAIL $t"
    done

## 2. Shell tests

    for t in automate/tests/*.sh; do bash "$t" >/dev/null 2>&1 && echo "ok   $t" || echo "FAIL $t"; done

## 3. Parity with the Python version

The `*_parity.py` tests run oca_public (the Python development version) and these programs on the same inputs and
compare the files byte for byte. They take `--public <oca_public>/python` (the README of automate/tests lists each
test's other options):

    python3 automate/tests/cores_parity.py --public ~/git/oca_public/python
    python3 automate/tests/news_parity.py --public ~/git/oca_public/python --record   # record network answers once

A model change lands in oca_public first; port it to C++ until its parity test shows 0 differences.

## 4. READMEs

    automate/readme_check.sh                       # every folder's README.md names every file in it
    python3 automate/oca_llms_full.py --check      # llms-full.txt matches AGENTS.md and docs/ai/

## 5. DataReel upgrades

DataReel is vendored in `cpp/3plibs/datareel` from a release tag (`VENDORED.txt` names it). To upgrade: replace the
folder from the new tag's `git archive`, update VENDORED.txt and the version in the READMEs, build to a scratch
folder, run sections 1 to 3, then install with `automate/oca_build.sh` (the person's OK).

## 6. Updating a node

    git pull                                       # the person's branch or tag
    automate/oca_build.sh --dry-run                # what would change
    automate/oca_build.sh                          # rename the changed programs in
    tail logs/oca_cip_manager.log                  # each manager logs "starting again into the new build" (no restart)
    cpp/bin/oca_ops check
