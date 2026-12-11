# prompts

The AI agent core's prompts (oca_cores/agent.h, `oca_cores agent`): one file per decision point; each keeps the output
format the agent reads. The public source carries generic examples (oca_public python/oca_cores/prompts); point
OCA_AGENT_PROMPTS at another folder to use your own. The agent reads only its day's context and writes only its
decision file.


| | |
|---|---|
| Status | production (pick_review) |
| Language | Markdown (prompt text) |
| Builds | nothing (read at run time from cpp/oca_cores/prompts; OCA_AGENT_PROMPTS overrides) |
| Runs from | cpp/bin/oca_cores agent --core NAME |
| Reads | nothing |
| Writes | nothing |
| Development version | oca_public python/oca_cores/prompts |

## Files

| File | What it is for |
|---|---|
| pick_review.md | review the core's CIP picks before the trader enters: keep or drop each (a drop = no new entry today) |
| trade_plan.md | an ai_trader core places its own trades: up to 5 {product, buy, stop, target, reason}, optional shared lessons; reads the report card, the shared lessons and the news per product |
| nightly_tune.md | an ai_trader core reviews its day after the flatten: setting proposals (applied inside ranges with etc/agent_self_tune.on) and lessons |
| trade_plan_policy.md | an AI policy core (etc/agent_policy.on, 11/27): the facts, the data and the output only, no preset strategy; entries with their own dollars, the agent's own policy (plan, risk strategy, stop / exit / sizing methods, caps), settings and lessons |
| nightly_tune_policy.md | an AI policy core's nightly review: rewrites its own policy from its results, setting proposals and lessons |
| hold_plan_policy.md | an AI policy core's TAM / FAM agent (hold_plan, at the model's run times): the facts, the model's view and the output only; what to hold in dollars with an optional stop and target, its own hold policy and caps, lessons |
