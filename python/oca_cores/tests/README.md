# tests

oca_cores unit tests.

## Files

| File | What it is for |
|---|---|
| __init__.py | the test package |
| test_registry.py | defaults, init and env, DEV refuses paper and live, bad manifests and registries, promotion window and open positions, API names match oca_apis |
| test_agent.py | the agent's decision check, its claude argv (tools limited to its folder) and the trader's decision_drops |
| test_agent_research.py | the 12/21 research inputs (oca_prod cf1c580's twin): the web search switch, the core's own learning lines, the experiments log, a closed AI short's entry reason in the shared lessons, the plan time ET to UTC |
| test_agent_policy.py | the 11/27 AI policy cores (oca_prod's agent_policy_test.py checks): windows with their own interval and the due slack, the policy prompt and context, the policy merged into agent/policy.json, entry dollars and AI_Plan / AI_Dollars rows, plan settings through the self-tune (any-mode, the trader's settings check), outcomes shared once, the nightly review rewriting the policy, the TAM / FAM hold_plan and the core's plan book |
| test_scoreboard.py | the core scoreboard: sums, drawdown, the current regime, the promote candidate |
| test_site_export.py | the ocacore.com site export on a fixture (make_fixture, shared with oca_prod's site_export_parity.py): days, trades, positions, AI cost per book, the kill switch, the owner's core left out, the list file |
