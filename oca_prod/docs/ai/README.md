# ai

Task guides for an AI agent that assists a person with OCA (start with [../../AGENTS.md](../../AGENTS.md): its rules
apply to every guide). Each guide gives the commands in order, what each one changes, and how to check it worked.
[../../llms-full.txt](../../llms-full.txt) holds AGENTS.md and these guides in one file.

| | |
|---|---|
| Status | production |

## Files

| File | What it is for |
|---|---|
| README.md | this index |
| building.md | tools, the CMake build, the self test, the windows, the GNOME entries |
| setup.md | a node: folders, the environment, the data root, first runs, cores, the process managers |
| keys.md | OCA's encrypted key store (`oca_keys`, EPDB): set up, unattended unlock (KMS / vault / command / RSA / key file), failures |
| data-connections.md | market data (Coinbase, Kraken, CoinGecko), news providers, the keys and where they come from |
| ai-traders.md | the AI agent cores: backends and their keys, cost caps, the kill switch, the trade limits |
| testing-and-upgrades.md | the unit tests, parity with the Python version, DataReel upgrades, updating a node |
| troubleshooting.md | read-only checks, problems by area, when to stop |
