# tests

open_crypto's CIP tests, converted to unittest with the same cases and expected values, plus a check that the CIP
trading day equals oca_common's plan day. Made-up market data only.

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| fakes.py | made-up hourly bars, a snapshot, a fake market and provider (open_crypto's, unchanged) |
| test_cip.py | pieces (products, rounding, ET days, trading day, scores, plans) and whole runs (outputs, market state, lists, gainers, weekend, failed coins, exit codes) |
| test_public.py | the public pages carry no vendor values; a leaking page is not written |
| test_validation.py | open_crypto's validation and confidence tests (run through oca_trader's pytest_compat) |
