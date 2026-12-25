# OCA ai_trader cores: a guide for AI agents

This guide is for an AI agent (Claude Code, or any other AI tool with a CLI or an API key). It covers how an OCA
ai_trader core works, how to set its options, and how to add a new one for CIP crypto day trades. It is the OCA twin
of OSA's `osa_public/docs/agents/osa_ai_trader.md` (handoff: claude_code_docs `OCA_AI_TRADER_HANDOFF_20261125.md`).
The same file is in oca_prod and oca_public `docs/agents/`.

NOTICE: rules-based research from public market data. It is not financial advice. Coinbase is the only venue (spot
long). Live trading is read-only until the owner gives the go. An AI trader core runs virtual, on a dev core.

## 1. What an ai_trader core is

A **core** is one complete trading setup: its own settings, lists, ledgers, virtual account and results. The
production core is `public`. Dev cores run beside it on the same market data (`data_mode: shadow`) and are compared
every night on the core scoreboard (`oca_cores scoreboard`, the 01:20 ET manager job).

An **ai_trader core** is a core whose agent places its **own** trades:

- The agent reads a context file: the core's CIP day trade picks, the top 20 CIP candidates, the market regime
  (crypto winter / bear / correction / bull, Fear & Greed, days to the halving), the breaking headlines, the
  trader's day so far, and the core's risk limits.
- Next to it, `inputs/` holds the judgment inputs: `market_regime.json`, `news_breaking.json`, `peak_hours.csv`,
  `learning.jsonl` (how past validated picks ended), `similar_today.jsonl` (how similar setups ended),
  `prints_today.jsonl` (each coin's last trades, to spot bots), `cone.json` (the forecast cone) and `patterns.json`.
- It writes one JSON decision, a **trade plan**, into the day's agent folder.
- The core's trader sizes every entry with the core's own risk settings and places and manages the orders (stop,
  target). The agent never places an order itself, and it can never go past the settings' limits.
- A missing, late or invalid decision changes nothing. A single bad entry is left out with a note, and the rest of
  the plan stands.

Without `own_trades`, an agent core only reviews the CIP picks (`pick_review/1`: it may only drop picks, and the
core's trader skips a dropped coin for 90 minutes). It can only make the trader more careful.

## 2. Plugging in an AI agent

The agent block lives in `$OCA_DATA/cores/<name>/core.json`. `oca_cores show <name>` (C++) and
`python3 -m oca_cores.registry show <name>` (Python) check it and refuse a bad key or value.

| key | values | meaning |
|---|---|---|
| `enabled` | true / false | the agent runs at all (default false) |
| `own_trades` | true / false | an ai_trader core: the trader trades only the agent's trade plans |
| `backend` | `claude_code` (default), `api`, `command` | how the agent is called |
| `auth` | `api_key` (default), `cli` | `cli`: the tool's own logged-in session, no key. `api_key`: the key named by `key_env`, from the environment or OCA's key store (`oca_keys set`) |
| `model` | text | the model name (`api` defaults to claude-opus-5-5; optional for `claude_code`) |
| `windows` | `[["09:00","12:00"]]` | the agent runs only inside these US Eastern windows (start included, end excluded). Empty: any time |
| `every_min` | 10 (default) | minutes between trade plans inside the windows |
| `timeout_sec` | 300 (default, 30-1800) | time limit of one agent run |
| `max_cost_usd_per_day` | e.g. 2 | no more agent runs that day once its runs cost this much (held positions are still managed) |
| `kill_if_net_negative_days` | e.g. 5 | the nightly scoreboard writes `agent/KILL` after this many cost days in a row where the day's net was under its AI cost |
| `price_usd_per_mtok` | `{"in": 3, "out": 15}` | backend `api`: the model's prices, so each run's cost is recorded |
| `command` | argv list | backend `command`: the agent CLI's argv. `{prompt}`, `{context_file}`, `{decision_file}` and `{folder}` are filled in (no shell) |
| `reply` | `file` (default), `stdout` | backend `command`: the agent writes the decision file itself, or prints the JSON on stdout |
| `key_env` | e.g. `OTHER_AI_API_KEY` | `auth api_key`: the variable that holds the key (default `ANTHROPIC_API_KEY`), from the environment, else the key store record (`other_ai`; [../keys.md](../../oca_prod/docs/keys.md)). It is handed to the command in that variable only |
| `key_file` | (ignored) | no plain key file since 12/10/2026: store the key with `oca_keys set` |
| `live_ok` | true / false | the agent may run on the production core or outside virtual (default false; the owner only) |

Keys never go into a core.json, an argv, a log or a plain file. Use `key_env` with the environment or the key store.

Examples:

```json
"agent": {"enabled": true, "own_trades": true, "backend": "claude_code", "auth": "cli",
          "model": "claude-sonnet-5-5", "windows": [["09:00", "12:00"]], "every_min": 20,
          "max_cost_usd_per_day": 2, "kill_if_net_negative_days": 5, "timeout_sec": 240}
```

```json
"agent": {"enabled": true, "own_trades": true, "backend": "command", "auth": "cli", "reply": "stdout",
          "command": ["other-ai", "exec", "--cd", "{folder}", "{prompt}"], "windows": [["09:00", "12:00"]]}
```

```json
"agent": {"enabled": true, "own_trades": true, "backend": "command", "auth": "api_key",
          "key_env": "OTHER_AI_API_KEY",
          "command": ["/path/to/other_ai_wrapper.sh", "{context_file}", "{decision_file}"]}
```

The prompt is `prompts/trade_plan.md` (`trade_plan_policy.md` for a policy core; oca_prod `cpp/oca_cores/prompts/`
holds the owner's own policies, oca_public `python/oca_cores/prompts/` generic examples with the same output format),
followed by the context and decision file paths. With `claude_code`, the tools are limited to reading the day's agent
folder and writing the one decision file: no Bash and no web fetch; web search only with `"web_search": true` in the
agent block (12/21, the owner's switch).

### Operating cost

Every run that reports a cost (Claude Code's `total_cost_usd` from its JSON output, in API-equivalent dollars even
on a Max plan; the `api` backend from its token counts and `price_usd_per_mtok`; a `command` CLI that prints
`total_cost_usd` in JSON) adds a line to the day's `costs.jsonl`. The nightly scoreboard
(`var/oca_scoreboard/scoreboard.json` and its summary line) shows each AI core's `ai_cost` and `net_after_ai`. The AI
trader has to pay for itself: use `max_cost_usd_per_day` to limit it and `kill_if_net_negative_days` to stop it when
it does not.

### The kill switch

`cores/<core>/agent/KILL` (any text; its first line is logged as the reason) stops the core's agent at once: no more
agent runs and no new AI entries. Positions already held keep their stops and targets. Remove the file to resume.
With `agent.enabled` false, an ai_trader core trades nothing new either: it never falls back to the CIP list. To stop
the whole core (its trader too), in oca_prod `automate/oca_core.sh remove NAME --apply` (dry run without `--apply`): its lines in
the live managers list `$OCA_DATA/etc/oca_managers.list` become `#off` lines and the supervisor stops its managers
within a minute, with no restart of anything else (12/23, [../NO_RESTART.md](../NO_RESTART.md)); `oca_core.sh add NAME
--apply` brings it back.

## 3. The decision: `trade_plan/1`

```json
{"schema": "trade_plan/1", "day": "YYYY-MM-DD", "side": "long",
 "entries": [{"product": "BTC-USD", "buy": 60000.0, "stop": 58800.0, "target": 62400.0, "reason": "..."}],
 "reason": "...", "context": "<the context file name>"}
```

- Up to 5 entries, with stop < buy < target. A product must be on the context's picks or candidates (`XXX-USD` or
  `XXX-USDC`).
- A bad entry is left out with a note (`BBB-USD left out: needs stop < buy < target`); the rest stands. A wrong
  schema, day or side refuses the whole plan.
- The newest valid plan of the day replaces the earlier ones and lasts all day. Entries already filled are kept.
- Each entry becomes a plan row (Model `ai_trader`, Entry_State `AI trade plan`, Entry_Style `Full size`, the CIP
  row of the product as its base when there is one). The trader skips the day trade score and peak hour gates for
  these rows (the agent picked them and their time), buys when the price reaches `buy`, then manages the stop and
  target. Every other entry gate (deny list, spread, depth, downtrend, regime, news, similar setups) still applies.

Files, in `$OCA_DATA/cores/<core>/agent/<day>/`:

| file | what it is |
|---|---|
| `trade_plan_HHMM.context.json` | the context the agent read |
| `trade_plan_HHMM.json` | the agent's decision |
| `inputs/` | the judgment inputs of the last run |
| `decisions.jsonl` | one line per run: status (applied / refused / skipped / off), why, entries, notes, cost |
| `runs.log` | the CLI runs: exit code, the end of stdout and stderr |
| `costs.jsonl` | one line per run with a cost |

## 4. The trading options

The trader sizes and limits whatever the agent asks for. Set these in the core's own
`cores/<core>/trading/trade_settings.json` (and the regime overlays `trade_settings_bear.json`,
`trade_settings_winter.json`). The trader reads them every cycle, so no restart is needed.

| setting | what it does |
|---|---|
| `max_risk_per_trade` | dollars lost at the stop per trade (the sizing) |
| `max_position_dollars` | the largest position |
| `max_total_exposure` | dollars in positions and working orders |
| `max_open_positions` | positions at once |
| `max_orders_per_day`, `goal_trades_per_day` | entries per day |
| `max_daily_loss` | a day's loss limit (virtual plays the day out) |
| `max_spread_pct`, `min_depth_usd` | skip a thin or wide market |
| `downtrend_gate`, `regime_gate` | skip or shrink entries in a falling coin or a bad market |

The `live_*` keys in the same file are the live trader's limits. Never change them from an agent.

## 5. Adding a new ai_trader core

1. `cpp/bin/oca_cores init <agent>_ai_trader --owner <owner>` (a virtual dev core, data_mode shadow). Name it
   `<agent>_ai_trader`, like `claude_code_ai_trader`.
2. Copy the production root's `trading/trade_settings*.json` into `cores/<name>/trading/` and tune them (section 4).
3. Set the agent block in `cores/<name>/core.json` (section 2) with `"own_trades": true`. Take `windows` from the
   peak hour profile (`screeners/cip/reports/cip_peak_hours.csv`, `cpp/oca_cip/peak.h`): start with the strongest
   window of the day.
4. Start the core's CIP manager and virtual trader manager: in oca_prod `automate/oca_core.sh add <name> --apply` (dry run
   without `--apply`; `--hold` adds TAM and FAM). It writes their lines in the live managers list
   `$OCA_DATA/etc/oca_managers.list` and the supervisor starts them within a minute (12/23, no restart; the
   repository's `automate/oca_managers.list` is only the template). In oca_public start them
   by hand (`automate/oca_cip_manager.sh --core <name> start`, `automate/oca_trader_manager.sh --core <name> start`).
   No crontab line is needed: the core's CIP manager runs `market_follow` every 5 minutes,
   and `automate/oca_run.sh` then runs `oca_cores agent --core <name> --point trade_plan --due`, which plans every
   `every_min` inside `agent.windows`.
5. Check it: `cpp/bin/oca_cores show <name>`, the core's `logs/oca_cip_manager.log`, its `logs/market_follow_*.log`
   (the agent's status line) and `agent/<day>/decisions.jsonl`.
6. A test run at a given time: `cpp/bin/oca_cores agent --core <name> --point trade_plan --at YYYY-MM-DDTHH:MM:SS`
   (Python: `python3 -m oca_cores.agent run --core <name> --at ...`). It calls the real agent and writes into that
   day's folder, so move the test plan aside afterwards. Tests use a stand-in (`OCA_AGENT_CLAUDE`) and a scratch
   `OCA_DATA`.

### Promotion and live

Compare the core on the nightly scoreboard first, after its AI cost. Expand it (more windows, a shorter `every_min`,
a higher cap, a bigger model) only if it beats the other cores after its cost. `oca_cores promote <name>` makes it the
production core, on its owner's word only. The agent runs on production or outside virtual only with
`agent.live_ok: true`, and live orders need the owner's go. An AI agent never turns these on by itself.

## 6. Rules for an AI agent that works on these files

- Change only the core you were asked to change. Never change the `live_*` settings, the production core, or the
  registry's `production`.
- Never read, write or log an API key. Use `key_env`; the person stores the key (`oca_keys set`).
- Keep the C++ (oca_prod `cpp/oca_cores/agent.h`, `registry.h`, `scoreboard.h`, `cpp/oca_trader/trader.h`) and
  Python (oca_public `python/oca_cores/agent.py`, `registry.py`, `scoreboard.py`, `python/oca_trader/trader.py`)
  versions the same. The parity tests are oca_prod `automate/tests/agent_parity.py`, `scoreboard_parity.py`,
  `cores_parity.py` and `trader_parity.py`.
- Run new jobs from the OCA managers, not new crontab lines.
- Expect bull and bear traps, and bots on the tape. Protect the capital first: a stop under real support, a target
  at least twice the risk away and clear of the ~1% round trip cost, no chasing a coin already far extended, no
  catching a panic flush before it turns. In a crypto winter, no trade is often the best trade.

## 7. Feedback, lessons, self-tuning and the today list (11/25)

OSA's 11/25 additions (osa_prod 1ea5fa2 / da88a38), in oca_prod `cpp/oca_cores/agent.h` and its oca_public twin
`python/oca_cores/agent.py` (`python3 -m oca_cores.agent run --core <name> --point nightly_tune`):

- **The report card.** Before each trade plan and nightly review, `inputs/feedback.json` holds the core's last 10 trade
  days (each trade and how it ended, from `screeners/cip/trader/cip_trader_trades.csv`) and its net after its AI cost.
  `inputs/news_by_product.json` holds each context coin's newest headlines (the news database, today and yesterday).
- **Shared lessons.** A trade plan or nightly review may add `"lessons": [{"kind": "lesson|news", "product": "", "text":
  ""}]` (5 at most). They go to `$OCA_DATA/var/oca_agent_learning/lessons.jsonl`, and every AI core reads the newest 60
  in `inputs/agent_lessons.jsonl`.
- **The nightly review** (`nightly_tune/1`, prompt `prompts/nightly_tune.md`): after each 23:55 flatten, the flatten job
  runs `oca_cores agent --core <name> --point nightly_tune --due` (once a day, outside the windows, inside the cost cap
  and the kill switch). Its `proposals` [{setting, value, reason}] are recorded in decisions.jsonl.
- **Guarded self-tuning.** Only with `cores/<name>/etc/agent_self_tune.on` (the owner's switch) are the proposals applied,
  and only these settings inside these ranges: max_risk_per_trade 25-100, max_open_positions 1-4, goal_trades_per_day
  1-8, max_position_dollars 500-6000, min_day_trade_score 0-90, max_spread_pct 0.2-1.0, min_depth_usd 10000-100000.
  A change goes to the file that sets the setting now (the regime overlay in use when it holds the key, else
  trade_settings.json); each changed file is backed up first (`<file>.bak_self_tune_<stamp>`) and the changes logged
  in `agent/<day>/self_tune.jsonl`. Never the `live_*` keys.
- **The today list.** `cores/<name>/etc/today_list.json` `{"source": "file:etc/today.txt", "max": 25}` (a .txt with one
  product a line, `#` comments, a bare symbol gets `-USD`; or a .json list / `{"products": [...]}`) names coins the
  screener may not have. Each trade plan writes them to `etc/today_list.txt`, puts them first in the context
  (`today_list`), and allows them in the plan. (OSA's Webull watchlist source has no Coinbase twin yet.)
- **Gemini** (`automate/oca_agent_gemini.py`, backend command): the key from the secrets database record
  `oca/gemini/ai/trader`; Google's busy (503) and rate (429) answers are retried twice, 15 s and 45 s apart.

Tests: oca_prod `automate/tests/agent_feedback_test.py` (`--public` runs it on the Python twin), `agent_parity.py`
(C++ against Python, the 11/25 cases included), `agent_gemini_test.py` and `agent_policy_test.py` (both run on
the Python twin with `--bin`; oca_public has the same `automate/oca_agent_gemini.py`).

## 8. Shorts, event wakes and the research inputs (12/08 to 12/21)

- **Early signals** (12/08): `inputs/early_signals.json` holds per perpetual coin the funding rate, its z score and
  the open interest change, per followed coin the last hour's buy share and book depth ratio, BTC's 4 hour change and
  the owner's token unlocks (`etc/oca_unlocks.json`).
- **OSA event wakes** (12/08): a CIP manager with `"event_wake": true` runs the core's trade plan at once when OSA's
  event bus (`OCA_OSA_BUS`) has new events (`inputs/osa_events.jsonl`, the last 24 hours); `"event_crypto_only":
  true` in the agent block skips events that touch no crypto or macro item.
- **AI shorts** (12/09): with `"ai_shorts": true` in the core's `trade_settings.json` (the owner's switch), a policy
  core's plan may name shorts `{product, side "short", sell, stop, target, dollars, hold_hours}` or covers on the coins
  with a Coinbase perpetual; `oca_winter` opens them on the core's virtual perps book (`virtual_winter`). A limit sell
  works from the first plan of the unbroken run of plans naming the same coin at the same price, never from a bar
  before that coin's last AI short closed (12/21).
- **Research inputs** (12/21): `inputs/books_scoreboard.json` (every OCA book's net and every perps setup's closed
  trades), `inputs/entry_levels_review.json` (whether the market reached the levels the core named today and
  yesterday, and whether the target or the stop came first), `inputs/experiments.jsonl` (its research log: a plan's
  `"experiments"`, up to 10 `{name, hypothesis, how, status, result}`, are appended to `agent/experiments.jsonl`) and
  `inputs/my_learning.jsonl` (the core's own lines of the shared lessons, the newest 500: its lessons and its closed
  trades with the reason it entered them).

Tests: oca_prod `agent_parity.py` (tp_research), `winter_parity.py` (ai_shorts, ai_shorts_run), `early_signals_test`;
oca_public `python/oca_cores/tests/test_agent_research.py`.

