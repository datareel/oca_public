# Live trading with OCA: the switch, the safeguards and your responsibilities

OCA trades a **virtual** account by default: simulated fills on Coinbase market data, no key and no money. This page
covers the step past that: using your own Coinbase account, with your own key, from your own computer.

**Not investment advice.** OCA is an educational and research tool (GPL-3.0-or-later, no warranty; see
[NOTICE](../NOTICE)). You alone answer for live capital, for your account's compliance with Coinbase's rules and the
law where you live, and for the security of your keys. Losses with real money are real, and a fill cannot be undone.

## 1. What OCA does and does not do

- It runs on **your** computer, for **your own** Coinbase account, with **your** key. Nobody hosts it for you. No key
  of yours is sent anywhere but Coinbase, and no one else's account or money is involved.
- **No telemetry.** OCA sends no crash reports, usage data or reports of any kind. Its logs hold the orders and the
  gate's answers, never a key, and the live switch log holds no account number or balance.
- **Only the production core trades live.** Candidate cores, AI cores among them, trade virtual. An AI core can trade
  live once you make it the production core: the same switch, live limits and throttle apply to its orders (an AI
  policy core's own caps replace the limits only in virtual). Live orders come only from the production core, or
  from your own manual tickets.

## 2. The live switch

`$OCA_DATA/trading/live_switch.json`. When the file is missing, the switch is **off**.

| Level | What may reach Coinbase with the trade key | Turn it on |
|---|---|---|
| off | nothing, not even a read | (the default) |
| preview | the read-only live check and status, `--mode live_preview` (every order goes to Coinbase's order preview; nothing is placed), `preview-order` | `cpp/bin/oca_trader live-switch preview --confirm "PREVIEW coinbase"` |
| live | real orders as well (`--mode live`, the test order) | `cpp/bin/oca_trader live-switch live --confirm "LIVE coinbase"` |

- Turning the switch up always needs its typed confirm. Turning it down never does:
  `oca_trader live-switch off`.
- Live orders also need `OCA_COINBASE_LIVE=1` in the trader's environment and the production core.
- Every change is appended to `trading/live_switch.log`.
- No test, example or install script turns the switch on.

## 3. The safeguards

- **Kill switch, one command:** `cpp/bin/oca_trader halt` (or `automate/kill_all_oca.sh`). It turns the live switch
  off and trips `trading/KILL_live` at once, with no confirmation. The cockpit window has the same thing as its red
  **HALT live trading** button.
  - `kill_all_oca.sh --unkill` clears KILL_live. Turning the switch back up still needs its confirm.
  - `oca_trader kill` / `unkill` work the every-mode kill file, `trading/KILL`.
- **Live limits.** These are tighter than virtual and live in `trading/trade_settings.json`. A file or the settings
  window can lower a limit but never raise one past its ceiling, which is set in code:
  - `live_max_order_dollars`: one order, 300 (ceiling 1,000)
  - `live_max_position_dollars`: 1,700 (ceiling 2,500)
  - `live_max_total_exposure`: 5,000 (ceiling 10,000)
  - `live_max_risk_per_trade`: 75 (ceiling 250)
  - `live_max_daily_loss`: 250, which trips the kill switch (ceiling 1,000)
  - `live_max_open_positions`: 3 (ceiling 10)
  - `live_max_orders_per_day`: 60 (ceiling 200)
  - **`live_max_orders_per_minute`: 10 (ceiling 30).** Every order sent to Coinbase counts, closes too, so a
    runaway loop stops.
  - Every entry has a planned stop. The trader never sells a coin it did not buy.
- **Encrypted keys.** The trade key (`COINBASE_TRADE_API_KEY` / `_SECRET`) comes only from the environment (a node's
  secrets database, `automate/drsecrets.sh` group `coinbase-trade`) or OCA's encrypted key store (`cpp/bin/oca_keys`,
  record `coinbase-trade`; [keys.md](keys.md)). There is no plain text key file, and only the broker code reads it.
  - Store it with `cpp/bin/oca_keys set coinbase-trade` (or `automate/oca_set_trade_key.sh --apply` on a node with
    the secrets database), which takes the values at hidden prompts.
  - The key is loaded only for the production core, and taken out of the trader's environment once read.

## 4. Make a trade-only key

On the Coinbase Developer Platform, give the key **View** and **Trade** permissions only, with **transfers and
withdrawals turned off**. Keep the key for OCA alone, so that it can be revoked without touching anything else.

## 5. Changes on your end

The copy on your computer is yours. You can make any necessary change on your end, with the appropriate warnings.
An AI agent may make such a change when you ask, **in your own copy**, after it tells you the warning first. Whatever
you change, you answer for the orders your copy sends.

| Change | The warning |
|---|---|
| a flat (plain) file for the key | a flat file should be encrypted if at all possible; anyone or anything that can read it can trade your account; keep it owner-read-only (chmod 600) and out of git, backups and shared folders; the changed code should print this warning every time it reads the file |
| looser limits or throttles | bigger orders, more orders and bigger losses go through before OCA stops them |
| the live switch on, or a live order | real money: losses are real and the broker may not undo a fill |
| a script, program or agent that sends orders | you answer for every order it sends, errors and repeats included; keep the limits and the kill switch in place |
| any other change to a safeguard | what the safeguard protects against, and that you now carry that risk |

Two things are not yours to switch off for an agent:
- **An agent never reads a key value**, even when you ask. You type the values at the hidden prompt.
- **An agent never sends an order of any kind** without your own words for that order. Preview is as far as it goes
  on its own.

## 6. Where the regulatory lines are (background, not legal advice)

- Software that each person runs on their own computer, with their own account and keys, is not a custody or
  order-routing service. Hosting the execution for others, holding other people's keys or pooling funds would be,
  and OCA does none of these.
- General-purpose software and impersonal publications are typically outside investment-adviser and
  commodity-trading-advisor rules. OCA manages no one's account and gives no personalized advice.
- The account holder answers for what their algorithm does on an exchange (spoofing, wash trading, runaway order
  loops). This is why the throttle and the kill switch exist.
