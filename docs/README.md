# docs

<img src="images/oca_icon/oca-icon.svg" alt="OCA" width="96" height="96">

Documents that are not one directory's README.

## Files

| File | What it is for |
|---|---|
| NO_RESTART.md | what a running OCA picks up with no restart (oca_prod's docs/NO_RESTART.md, the development version's part) |
| DEVELOPMENT_MODEL.md | why OCA has a Python development version and a C++ production version, which to use, how code moves from one to the other |
| RELEASING.md | how a tagged source release is made: the checks, version and tag, the source archives (automate/make_source_release.sh), the public history |
| README_FORMAT.md | the README.md format every directory follows (checked by automate/readme_check.sh) |

## Directories

| Directory | What it is for |
|---|---|
| agents/ | guides for AI agents: the ai_trader cores (oca_ai_trader.md) (it has its own README.md) |
| images/ | the OCA logo set every document, GUI and package uses (it has its own README.md) |
