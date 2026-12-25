# AI agent cores

Rules: [AGENTS.md](../../AGENTS.md) section 1 (rule 5: every trading change is the person's). The full guide is
[../agents/oca_ai_trader.md](../agents/oca_ai_trader.md); this page is the short path.

An AI agent core is a core (its own settings, ledgers and **virtual** account; live only once the person makes it
the production core, [../LIVE_TRADING.md](../LIVE_TRADING.md)) where an AI model writes the trade
plan within hard limits the code enforces: position size, stops, the daily loss limit, the kill switches. The model
never places an order itself: `oca_trader` checks and executes its plan.

## 1. Backends

| `backend` | Key | How it runs |
|---|---|---|
| `claude_code` | none with `auth: cli` (a logged-in `claude` CLI) | `claude -p` on the core's prompt and context file |
| `api` | `ANTHROPIC_API_KEY` (or `key_env`): the environment or `oca_keys set anthropic` | the Anthropic Messages API |
| `command` | the tool's own login, or `key_env` (the environment or the keys store) | any AI CLI: argv with `{prompt}`, `{context_file}`, `{decision_file}`, `{folder}` placeholders |

`automate/oca_agent_gemini.py` is a `command` plug-in for Gemini (`GEMINI_API_KEY`). Keys never go into
core.json, an argv or a log.

## 2. Make one (the person approves each step)

    cpp/bin/oca_cores init ai_test --base public       # a virtual core from the production settings
    # edit cores/ai_test/core.json: the "agent" block, e.g.
    #   {"enabled": true, "own_trades": true, "backend": "claude_code", "auth": "cli",
    #    "windows": [["09:00","12:00"]], "every_min": 20, "max_cost_usd_per_day": 2,
    #    "kill_if_net_negative_days": 5, "timeout_sec": 240}
    cpp/bin/oca_cores show ai_test
    cpp/bin/oca_cores agent --core ai_test --point trade_plan   # one run by hand

The prompts are files: oca_public ships generic examples; write your own trading policy.

## 3. Limits and stops

| Control | Effect |
|---|---|
| `windows`, `every_min` | when the agent runs (US Eastern) |
| `max_cost_usd_per_day` | no more runs that day after this AI cost |
| `kill_if_net_negative_days` | the nightly scoreboard stops the agent after N days where net < AI cost |
| `cores/<core>/agent/KILL` | any file there stops the agent at once (`touch` it; remove to resume, the person's call) |
| `trade_settings.json` | the hard trade limits every core shares; the agent cannot change them |
| `web_search` (agent block) | `true` lets a `claude_code` run use web search (off by default; the owner's switch) |
| `event_crypto_only` (agent block) | an OSA event wake runs the model only for events that touch crypto or macro items |

## 4. Watch it

    cpp/bin/oca_cores scoreboard            # every core, after its AI cost
    cpp/bin/oca_trader status --mode virtual --core ai_test
    ls -t $OCA_DATA/cores/ai_test/agent/    # the runs: prompt context, decision, cost; experiments.jsonl (its research log)

The inputs each run reads (report card, shared lessons, early signals, OSA events, research inputs) are listed in
[../agents/oca_ai_trader.md](../agents/oca_ai_trader.md) sections 7 and 8.
