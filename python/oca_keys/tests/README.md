# tests

oca_keys tests. Scratch EPDB databases with made-up values (skipped without epdb_auth_tool); never the person's own
store.

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| test_keys.py | the store (password and key file unlock), the unlock settings, base64 and the command splitter, the key source (the environment first, then the store; trading keys refused; the record names) |
