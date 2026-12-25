# oca_cores

The model core registry: which cores exist, which one is production, where each core's data lives, and the
environment that points every OCA program at a core. Same files as oca_prod: `$OCA_DATA/cores/registry.json` and
`$OCA_DATA/cores/<name>/core.json`. DEV rule (owner 11/18): in oca_public every core runs virtual (or replay);
a manifest asking for paper or live is refused.

| | |
|---|---|
| Status | being built (phase 3) |
| Language | Python 3.9+ (standard library) |
| Runs from | imported by the managers and models; `python3 -m oca_cores.registry list / show / env / init / promote` |
| Reads | `$OCA_DATA/cores/`, the production root's `trading/*/*/<day>.jsonl` ledgers (promotion check) |
| Writes | `$OCA_DATA/cores/registry.json`, `$OCA_DATA/cores/<name>/core.json` |
| Production version | oca_prod cpp/oca_cores |
| Development version | osa_public python/osa_sip/osa_sip/cores/registry.py (the model) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| registry.py | registry and manifests, stages per model (cip, tam, fam), run-mode rules, core env, init, promotion after the flatten with no open positions |
| agent.py | the AI agent cores (off by default; 11/25 OSA's ai_trader framework; oca_prod agent.h twin): `python3 -m oca_cores.agent run --core NAME [--point pick_review|trade_plan|nightly_tune] [--due]`; pick_review drops picks (decision_drops), trade_plan places an ai_trader core's own entries (plan_rows); backends claude_code, api and command; kill switch agent/KILL, windows, daily cost cap, costs.jsonl, the judgment inputs in agent/<day>/inputs/; 11/25 (OSA 1ea5fa2 / da88a38): the today list (etc/today_list.json), the report card / shared lessons / news per product inputs, up to 5 lessons per decision shared in var/oca_agent_learning/lessons.jsonl, and nightly_tune after the flatten with guarded self-tuning (etc/agent_self_tune.on, SELF_TUNE_RANGES only, backups, agent/<day>/self_tune.jsonl). 12/21 (oca_prod cf1c580's twin): inputs books_scoreboard.json (var/oca_scoreboard/books.json + every core's winter book per setup), entry_levels_review.json (what the core's own levels of today and yesterday did on the 5 minute bars), experiments.jsonl and my_learning.jsonl (the core's own lines of the shared learning file, newest 500); a plan's "experiments" (up to 10 {name, hypothesis, how, status, result}) go to agent/experiments.jsonl; closed AI shorts carry entry_reason, opened and closed into the shared lessons; core.json agent.web_search true lets the claude_code run use WebSearch |
| prompts/ | the agent's prompts (pick_review, trade_plan, nightly_tune, their _policy versions and hold_plan_policy): generic examples with the same output format as oca_prod's; the owner's own policies stay in private oca_prod |
| scoreboard.py | the core scoreboard (11/24; oca_prod scoreboard.h twin): `python3 -m oca_cores.scoreboard` -> var/oca_scoreboard/scoreboard.json, with each AI core's cost, its net after it and the auto-kill (agent/KILL) |
| site_export.py | the ocacore.com site export (12/04; oca_prod site_export.h twin): `python3 -m oca_cores.site_export [--data MAIN] [--out FILE] [--now EPOCH]` -> ocacore/oca_cores.json (ocacore-site/1, websites tools/ocacore/SITE_EXPORT_CONTRACT.md): the public cores' score, days, open positions and last 50 closed trades; the owner's core is never in it; 12/08 (the owner): one AI core only, keys cip_ai / tam_ai / fam_ai shown as "AI Trader", every key and text scrubbed of AI model and vendor names; DEV never uploads it |

## Directories

| Directory | What it is for |
|---|---|
| tests/ | unit tests on a scratch data root |
