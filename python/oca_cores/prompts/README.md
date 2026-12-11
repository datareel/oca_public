# prompts

The AI agent core's prompts (oca_cores/agent.h, `oca_cores agent`): one file per decision point. These are generic
examples for the public source (owner 12/09/2026): OCA's own prompt policies are internal and live only in the private
oca_prod repo (cpp/oca_cores/prompts); point OCA_AGENT_PROMPTS at your own folder to use your own. Each file keeps the
output format the agent reads. The agent reads only its day's context and writes only its decision file.

| | |
|---|---|
| Status | production (pick_review) |
| Language | Markdown (prompt text) |
| Builds | nothing (read at run time from python/oca_cores/prompts; OCA_AGENT_PROMPTS overrides) |
| Runs from | python3 -m oca_cores.agent run --core NAME |
| Reads | nothing |
| Writes | nothing |
| Production version | oca_prod cpp/oca_cores/prompts (private; not published) |

## Files

| File | What it is for |
|---|---|
| pick_review.md | review the core's CIP picks before the trader enters: keep or drop each (a drop = no new entry today) |
| trade_plan.md | an ai_trader core places its own trades: up to 5 {product, buy, stop, target, reason}, optional shared lessons; reads the report card, the shared lessons and the news per product |
| nightly_tune.md | an ai_trader core reviews its day after the flatten: setting proposals (applied inside ranges with etc/agent_self_tune.on) and lessons |
| trade_plan_policy.md | an AI policy core (etc/agent_policy.on, 11/27): the facts, the data and the output only, no preset strategy; entries with their own dollars, shorts on the perpetual coins when the owner sets ai_shorts (12/09), the agent's own policy (plan, risk strategy, stop / exit / sizing methods, caps), settings and lessons |
| nightly_tune_policy.md | an AI policy core's nightly review: rewrites its own policy from its results, setting proposals and lessons |
| hold_plan_policy.md | an AI policy core's TAM / FAM agent (hold_plan, at the model's run times): the facts, the model's view and the output only; what to hold in dollars with an optional stop and target, its own hold policy and caps, lessons |
