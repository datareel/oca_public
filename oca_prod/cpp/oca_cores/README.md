# oca_cores

The model core registry: which cores exist, which one is production, where each core's data lives, and the
environment that points every OCA program at a core. The twin of oca_public's python/oca_cores/registry.py with the
same files (`$OCA_DATA/cores/registry.json`, `$OCA_DATA/cores/<name>/core.json`), commands and output
(automate/tests/cores_parity.py). This is the production checkout: only the production core may run paper or live;
every other core runs virtual or replay (owner 11/18).

| | |
|---|---|
| Status | step 8a: built and parity-tested; used by oca_trader's paper / live gate and automate/oca_run.sh --core |
| Language | C++17 |
| Builds | `oca_cores` -> cpp/bin/oca_cores |
| Runs from | by hand (`oca_cores list / show / env / init / promote / check-mode`); oca_run.sh and oca_trader read the registry |
| Reads | `$OCA_DATA/cores/`, the production root's `trading/*/*/<day>.jsonl` ledgers (promotion check) |
| Writes | `$OCA_DATA/cores/registry.json`, `$OCA_DATA/cores/<name>/core.json` (init and promote only), `$OCA_DATA/ocacore/oca_cores.json` (site) |
| Development version | oca_public python/oca_cores |

## Files

| File | What it is for |
|---|---|
| registry.h | registry and manifests, stages per model (cip, tam, fam), run-mode rules, core env, init, promotion after the flatten with no open positions |
| agent.h | the AI agent cores (off by default; 11/25 OSA's ai_trader framework, claude_code_docs OCA_AI_TRADER_HANDOFF_20261125.md): `oca_cores agent --core NAME [--point pick_review|trade_plan|nightly_tune] [--due]`. pick_review (a review core) may only drop the core's CIP picks; trade_plan (an ai_trader core, agent.own_trades) places up to 5 long entries {product, buy, stop, target} that the core's trader trades alone (plan_rows, Model ai_trader). Backends claude_code (the logged-in `claude -p`, no key), api (one Messages API request; key_env or the chmod 600 key_file) and command (another AI's CLI, an argv with {prompt} {context_file} {decision_file} {folder}, no shell). Before any call: the kill switch agent/KILL, the US Eastern windows [[start, end]], the daily cost cap; every_min with --due. Context, inputs/ (the judgment inputs), decisions.jsonl, runs.log, costs.jsonl in cores/<core>/agent/<day>/. A dev core in virtual only unless the owner sets live_ok. 11/25 (OSA 1ea5fa2 / da88a38; oca_public agent.py has the twin, agent_parity.py): the core's today list (etc/today_list.json, a txt or json file of products, allowed in its plans), the report card / shared lessons / news per product inputs, up to 5 lessons per decision shared in var/oca_agent_learning/lessons.jsonl, and the nightly_tune point after the flatten with guarded self-tuning (etc/agent_self_tune.on; SELF_TUNE_RANGES only; the file in use backed up; agent/<day>/self_tune.jsonl). 12/09 AI shorts: with the owner's trade_settings key ai_shorts true, a policy core's trade plan may name shorts {product, side "short", sell, stop, target, dollars, hold_hours} or covers {side "short", cover true} on the coins with a Coinbase perpetual (context short_products, short_book); oca_winter opens them on the core's virtual_winter book; closed shorts go into the shared lessons once (agent/short_outcomes_seen.json); the self-tune never changes ai_shorts. 12/21 (personal: "out of the box thinking"): the policy prompt carries a research mandate (at least two small live experiments a day, entries the market reaches); inputs books_scoreboard.json (var/oca_scoreboard/books.json + every core's winter book per setup), entry_levels_review.json (what the core's own levels of today and yesterday did on the 5 minute bars) and experiments.jsonl; a plan's "experiments" (up to 10 {name, hypothesis, how, status, result}) go to agent/experiments.jsonl; core.json agent.web_search true lets the claude_code run use WebSearch |
| scoreboard.h | the nightly core scoreboard (11/24): every core's trader days overall, last 10 / 20 days and in the current regime (trades, wins, net, fees, expectancy, max drawdown, AI cost from agent/<day>/costs.jsonl and the net after it), promote candidates (30+ trades in the regime, better expectancy than production), the auto-kill (agent.kill_if_net_negative_days cost days in a row with the net under the AI cost writes agent/KILL); `oca_cores scoreboard` -> var/oca_scoreboard/scoreboard.json, the 01:20 scoreboard job (email + push of the summary) |
| site_export.h | the ocacore.com site export (12/04, claude_code_docs OCA_OCACORE_SITE_EXPORT_HANDOFF_20261204.md): `oca_cores site [--data MAIN] [--out FILE] [--now EPOCH]` -> $OCA_DATA/ocacore/oca_cores.json in websites tools/ocacore/SITE_EXPORT_CONTRACT.md's `ocacore-site/1`: per public core the score (with AI cost and net after it), one equity point per calendar day, open positions with stop and targets, the last 50 closed trades with the entry reason and exit. Cores (12/09, rule based and AI side by side): cip_rules, tam_rules, fam_rules (the production core's three books), cip_ai, tam_ai, fam_ai (the claude_code_ai_trader core, shown as "AI Trader"), or etc/ocacore_site.json; the owner's core never. Each core's code name (core.json "public_name"; the production core's is cores/<production>/core.json) is exported as "code_name": the real core name stays private, and promoting another core shows that core's code name. 12/08 (personal): no AI model is ever named in public and only one AI core is published (the first AI entry's core): every key and text is scrubbed of model and vendor names (scrub_ai_text / scrub_ai_key). The CIP manager runs it (automate/oca_run.sh site_export) at :05 :20 :35 :50 and 23:58 and uploads just that file |
| oca_cores.cpp | the program (`agent-rows`: an ai_trader core's plan rows as JSON, for agent_parity.py) |
| prompts/ | the agent's prompts (pick_review.md, trade_plan.md), the same text as oca_public python/oca_cores/prompts |

## Build and test

    cmake --build cpp/build --target oca_cores
    automate/tests/cores_parity.py --public <oca_public>/python --dir <scratch>

## Notes

Promotion switches the registry only: no data moves. It is allowed from 23:55 ET to 01:00 ET with no open position
or working order in the production root's ledgers for the OCA day; --force overrides both. OCA_CORE_MAIN_DATA keeps
the main root, so a program started inside a core's environment finds the registry.
