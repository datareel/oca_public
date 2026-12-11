# oca_settings

The OCA settings window: view and change every setting that can change while OCA runs, with no restart (OSA's
settings GUI carried over; oca_public's Tk window `automate/oca_settings_gui.sh` has the same tabs, files and change
records). Tabs: Trader (trade_settings.json by group, with the Live real money limits), Models (CIP / TAM / FAM),
Managers (the process managers' files), Change history (every change of every file; restore any of them).

| | |
|---|---|
| Status | production |
| Language | C++17, wxWidgets 3.3 (static) |
| Builds | `oca_settings` -> cpp/bin/oca_settings |
| Runs from | by hand: `cpp/bin/oca_settings [--core NAME] [--data DIR]` |
| Reads | `trading/trade_settings.json`, `etc/oca_cip.json`, `etc/oca_tam.json`, `etc/oca_fam.json`, the managers' `etc/` files, `db/settings/changes.jsonl`, `cores/` |
| Writes | the same settings files, `db/settings/changes.jsonl`, `db/settings/backups/` (Save and Restore only) |
| Development version | oca_public python/oca_trader/settings_gui.py |

## Files

| File | What it is for |
|---|---|
| oca_settings.cpp | the window: the file tabs (form, changed / bad colours, impact panel), save with checks and a note, the live limits confirmation, the history and restore |

## Build and test

    automate/oca_build.sh oca_settings
    automate/tests/settings_store_parity.py --public ~/git/oca_public/python --dir /tmp/ssp    # its store

## Notes

Nothing is written until Save. A change of a live_* limit on production asks for a confirmation in red; setting
downtrend_gate to block needs BLOCK typed (the owner's OK). Who saved is the login name. The picker shows the
production root and each dev core (cores/<name>/).
