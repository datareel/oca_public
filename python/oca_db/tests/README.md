# tests

oca_db tests on a scratch data root.

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| test_db.py | class ids and parents, market members equal the record layouts, typed rows, refused members, the CIP and learning feeds, re-running a feed adds nothing, realtime market events, the journal's refusals / missed / scorecard, settings history; journal LossReview objects |
| test_writer.py | writer.py with the datareel module: a day from JSONL rows read back, its export imported into a second day (the same export), a feed run again, bad rows, the crash repair of the day head, an older format refused, one writer at a time, key order |
| test_reader.py | reader.py without a database file: an object block decoded (every member type), bad blocks, the commit block, the export's number and string forms; whole PROD days are oca_prod's db_reader_parity.py |
