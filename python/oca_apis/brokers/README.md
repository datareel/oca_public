# brokers

The broker side of the API stack. API names `virtual` and `coinbase` (Coinbase only, owner 11/18); modes
`virtual`, `paper`, `live`. oca_public is DEV and trades virtual only (owner 11/18): `registry.gate` refuses paper
and live here. The Coinbase broker runs in this repo only on recorded replies, for parity tests; it never opens a
connection or reads a trading key. The virtual broker (the realistic fill model) is phase 4, in oca_trader.

| | |
|---|---|
| Status | being built (phase 2) |
| Language | Python 3.9+ (standard library) |
| Production version | oca_prod cpp/oca_apis brokers (paper and live run only there) |
| Development version | open_crypto python/oca_cip/oca_cip/broker/coinbase_live.py (reference only) |

## Files

| File | What it is for |
|---|---|
| __init__.py | the package |
| base.py | the Broker interface, ORDER and FILL layouts, BrokerError classes (infra, auth, reject, rate; unknown state), check_order |
| coinbase.py | the Coinbase broker on recorded replies: create-order request bodies, reply-to-error mapping, account, positions, fills |
| registry.py | API names, modes, the live gate (DEV = virtual only), make() |
| rules.py | Coinbase's product rules shared with the virtual broker: status flags, min size, increments, limit price protection, post-only crossing |
