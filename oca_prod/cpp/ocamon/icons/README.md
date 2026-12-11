# icons

The OCA icon (amber coin on the navy tile, the ocacore.com site style) of the windows' title bars and task bar entries, in each size, and the script that embeds them.

| | |
|---|---|
| Status | production |
| Language | Python (the generator only) |
| Builds | nothing (make_icon_header.py writes ../oca_icon_png.h) |
| Runs from | by hand, after the OCA site style icons change |
| Reads | claude_code_docs ocacore/site_style_icons/oca_icon/png/oca-icon-<size>.png (copied here as is; the same set is in docs/images/oca_icon) |
| Writes | ../oca_icon_png.h |
| Development version | none |

## Files

| File | What it is for |
|---|---|
| make_icon_header.py | writes ../oca_icon_png.h from the oca_icon_<size>.png files |
| oca_icon_16.png | 16 px icon |
| oca_icon_24.png | 24 px icon |
| oca_icon_32.png | 32 px icon |
| oca_icon_48.png | 48 px icon |
| oca_icon_64.png | 64 px icon |
| oca_icon_128.png | 128 px icon |
| oca_icon_256.png | 256 px icon |

## Build and test

    python3 make_icon_header.py
