# tests

Unit tests for oca_common. `test_clock.py` holds the day-rule cases shared with the oca_prod C++ clock test.

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| test_clock.py | plan day before and after the flatten, weekends, DST day lengths, ET stamps, bad times |
| test_flags.py | no flags = allowed; each flag; a core reads the main root's flags |
| test_logsetup.py | log line format and the log file under logs/ |
| test_paths.py | data root defaults and presets, folders, database folders |
| test_settings.py | defaults, atomic save, unknown keys kept, a non-object refused |
| test_model_settings.py | model settings files: defaults, file then flags, a bad file refused whole + recorded + cleared when good, allowed keys, flags given, CIP keys = Settings fields, the CIP run reads etc/oca_cip.json |
| test_settings_files.py | the settings window's model and manager files: catalog (CIP keys, kinds, help), save / stale / nothing changed / note / backup / record / restore, model and manager checks, the window model, impact lines |
