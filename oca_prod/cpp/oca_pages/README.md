# oca_pages

The OCA pages, byte for byte the same as oca_public's (python/oca_cip/htmlkit.py, report.py, summary.py, oca_hold/report.py and
public.py and the pages that follow): include fragments (one `<div class="oca">` a PHP page includes) and stand-alone copies, styled by
oca_cip.css. The model programs write them next to their data files.

| | |
|---|---|
| Status | step 12: the shared kit, the CIP pages and their public copies built and parity-tested (automate/tests/cip_run_parity.py --public-pages); the validation and confidence pages (validate_parity.py); the trader page; the TAM / FAM pages (hold_parity.py, fake and live, tam and fam) |
| Language | C++17 (header only) |
| Builds | used by oca_cip_run, oca_cip_validate, oca_trader and oca_hold |
| Writes | through the programs: `screeners/cip/reports/cip_report.inc.html`, `cip_report.html`, `archive/cip_report_<stamp>.html`, `cip_gainers_<w>.inc.html`, `cip_peak_hours.inc.html`, the public copies (`cip_report_public.inc.html`, `cip_gainers_<w>_public.inc.html`, `cip_market_public.json`), `screeners/cip/css/oca_cip.css`; `screeners/<tam|fam>/reports/<key>_top10.inc.html`, `<key>_top10_public.inc.html`, `<key>_top10.html`, `archive/<key>_top10_<stamp>.html`, `profiles/<user>/reports/<key>/<list>.html` / `.inc.html`, `screeners/<key>/css/oca_cip.css` |
| Development version | oca_public python/oca_cip (htmlkit.py, report.py, summary.py) |

## Files

| File | What it is for |
|---|---|
| htmlkit.h | escaping, number formats, badges, meters, crumbs, fragment, stand-alone page, the sortable table and its script |
| cip_pages.h | the CIP report (market strip, day trade cards with price charts, summary timeline, levels grid, every coin), gainers, peak hours |
| validation_pages.h | the validation day pages (and the latest, and the public copies), the confidence model (cip_confidence.json) and its page |
| trader_page.h | the trader page (account, equity curve, days, trades, open orders; the public copy), its CSV files and cip_trader.json |
| hold_pages.h | the TAM / FAM pages: top 10 cards with each plan (entry, average-down levels, sell points, stop, times, warnings, history), plans still open, closed plans and the scoreboard, every analyzed coin, the watch list pages, the open site's copy (levels as % from the top of the entry zone, no prices) |
| cip_public.h | the open website's CIP copies from the published CSVs: no prices, the plan in %, the price-leak check |

## Directories

| Directory | What it is for |
|---|---|
| static/ | oca_cip.css and oca_favicon.ico, the same bytes as oca_public's python/oca_cip/static |
