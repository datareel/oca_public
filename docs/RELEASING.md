# Releasing oca_public

How a tagged oca_public source release is made. OCA is released as source code only: no binaries, wheels or
installers are published (license rules, 12/09/2026). Nothing here tags, pushes or uploads by itself.

## Checks (all must pass on the release commit)

    automate/tests/run_tests.sh                       # every Python suite on a scratch OCA_DATA, then readme_check
    automate/public_release_check.sh --ref <commit>   # private names, key material and binaries in every tracked file

The C++ production version in `oca_prod/` is built and tested before the copy is refreshed (its own README); the copy
is never edited in this repo.

## Version and tag

The version is `version.txt` (for example `2026.103`). The release commit changes `version.txt` on master; the tag is
the version itself (`2026.103`, annotated), the same as OSA's release tags.

A beta adds `-betaN` (`2026.103-beta1`, the first public release, owner 12/10/2026): the tag is the same text, the
GitHub release is marked **pre-release**, and the archives carry it in their names (`oca_public-2026.103-beta1.tar.gz`).
The ocacore.com downloads page marks a beta version with a beta badge.

## Source archives

    automate/make_source_release.sh --ref <tag>          # dry run: checks, lists what it would write
    automate/make_source_release.sh --go --ref <tag>     # release-<version>/: oca_public-<version>.tar.gz, .zip,
                                                         # each with .sha256, and SHA256SUMS

The archives are `git archive` of the tagged commit (tracked files only) and are refused when they hold a binary.
They are attached to the GitHub release of the tag and copied, with their `.sha256` files, to the website's
`/downloads/oca/` folder, where the site's one downloads page (`/downloads/`, with OSA and OOA beside OCA) lists them
while the OCA source switch is on.

## History

The public repository starts from one root commit made from the first release's tree; the development history stays
in the private repository. Later releases are ordinary commits on top of that root.
