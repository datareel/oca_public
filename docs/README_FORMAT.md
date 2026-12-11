# The README.md format

Every oca_public directory has a README.md that names every file and every subdirectory in it, with what each one is
for (owner, 2026-11-16). `automate/readme_check.sh` checks it before every merge to master.

```markdown
# <directory name>

<One paragraph: what this directory is for, which process or person uses it, and where it sits in the run.>

| | |
|---|---|
| Status | production / shadow / being built / reserved |
| Language | Python (or bash) |
| Builds | none (Python) or the oca_prod target it is ported to |
| Runs from | <cron line / manager / launcher / by hand> |
| Reads | <oca_data paths> |
| Writes | <oca_data paths> |
| Databases | <store name>: <schema section or doc> |
| Production version | <oca_prod path, or none yet> |
| Development version | <open_crypto path (reference only), or none> |

## Files

| File | What it is for |
|---|---|
| <file> | <one line> |

## Directories

| Directory | What it is for |
|---|---|
| <name>/ | <one line> (it has its own README.md) |

## Build and test

    <commands>

## Notes

<Switches, rollbacks, known limits. Short.>
```

- Leave out the rows of the top table that don't apply, and the Files or Directories section when there is none.
- A file row's first cell is the file name exactly; a directory row's first cell ends in `/`.
- Vendored trees (`.readme_skip`) are named in their parent's README and keep their own docs; the check does not go
  inside them.
