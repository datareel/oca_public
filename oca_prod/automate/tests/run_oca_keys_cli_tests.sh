#!/bin/bash
# Copyright (c) 2026 DataReel Software Development
# SPDX-License-Identifier: GPL-3.0-or-later
# Licensed under the GNU GPL v3 or later with the additional terms in
# NOTICE. Not financial advice: for data analysis only.
#
# run_oca_keys_cli_tests.sh OCA_KEYS FAKES_DIR (cpp/bin/oca_keys, or any program taking `keys ...`, e.g. the Python
# twin; default cpp/bin/oca_keys automate/tests/keys_fakes): `oca_keys` end to end on a scratch EPDB database (made-up values; never
# the person's own database), where each key comes from (`oca_keys source`), and the database password from a KMS,
# a vault or a command (`oca_keys kms`) through the made-up CLIs in FAKES_DIR (no network, no account), plus the
# smart card wiring. Skipped when epdb_auth_tool is not installed.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
OCA=${1:-$HERE/../../cpp/bin/oca_keys}
FAKES=$(cd "${2:-$HERE/keys_fakes}" && pwd)
command -v epdb_auth_tool >/dev/null 2>&1 || { echo "skipped: no epdb_auth_tool (EPDB is not installed)"; exit 0; }
T=$(mktemp -d "${TMPDIR:-/tmp}/oca_test_keys_cli.XXXXXX") || exit 1
trap 'rm -rf "$T"' EXIT
fail() { echo "FAIL $*"; exit 1; }
ok() { echo "ok   $*"; }
unset COINBASE_API_KEY COINBASE_API_SECRET COINBASE_TRADE_API_KEY COINBASE_TRADE_API_SECRET ANTHROPIC_API_KEY GEMINI_API_KEY OCA_KEYS_KEY_FILE OCA_KEYS_RSA OCA_KEYS_SMARTCARD
export OCA_KEYS_DB="$T/keys/oca_keys.ehd"
PW=scratch-password-1

"$OCA" keys path | grep -qx "$OCA_KEYS_DB" || fail "keys path"
"$OCA" keys list </dev/null 2>&1 | grep -q "no keys database at $OCA_KEYS_DB (make one with: oca_keys init)" || fail "keys list with no database"
echo short | "$OCA" keys init 2>&1 | grep -q "at least 8 characters" || fail "keys short password"
echo $PW | "$OCA" keys init | grep -q "made the keys database $OCA_KEYS_DB" || fail "keys init"
[ "$(stat -c %a "$T/keys")" = 700 ] || fail "keys folder mode"
echo $PW | "$OCA" keys list | grep -q "no keys" || fail "keys list empty"
printf '%s\nusername=MADE-UP-ID\npassword=MADE-UP-SECRET\n' $PW | "$OCA" keys set coinbase > "$T/k1" || fail "keys set"
grep -q "saved coinbase (username, password)" "$T/k1" || fail "keys set output"
grep -q "MADE-UP" "$T/k1" && fail "keys set printed a value"
printf '%s\npassword=MADE-UP-MODEL\n' $PW | "$OCA" keys set gemini > /dev/null || fail "keys set gemini"
echo $PW | "$OCA" keys check coinbase anthropic > "$T/k2"; [ $? = 3 ] || fail "keys check exit code"
grep -q "coinbase  username set password set" "$T/k2" || fail "keys check"
grep -q "anthropic  missing" "$T/k2" || fail "keys check missing"
echo wrong-password | "$OCA" keys list 2>&1 | grep -q "stays locked" || fail "keys wrong password"
ok "keys init, set, list, check (scratch EPDB database)"

# Where each key comes from: the environment first, then the database (here unlocked by an unlock command,
# a made-up password manager; no password file: OCA keeps no password in a plain file)
"$OCA" keys source COINBASE_API_KEY </dev/null 2>&1 | grep -q "is locked: no unlock method" || fail "keys source locked with no terminal"
"$OCA" keys --password-file /dev/null list </dev/null 2>&1 | grep -q "no password file" || fail "keys --password-file refused"
OCA_KEYS_PASSWORD_FILE=/dev/null "$OCA" keys source COINBASE_API_KEY </dev/null 2>&1 | grep -q "no password file" || fail "OCA_KEYS_PASSWORD_FILE refused"
export FAKE_LOG="$T/fake.log" FAKE_STORE="$T/fakestore"; mkdir -p "$FAKE_STORE"; : > "$FAKE_LOG"
koca() { PATH="$FAKES:$PATH" "$OCA" "$@"; }
printf '%s\n' $PW > "$FAKE_STORE/cmdpw"
echo $PW | koca keys kms setup --provider command --unlock-command "pwcmd --get oca" > /dev/null || fail "keys source: unlock setup"
koca keys source COINBASE_API_KEY COINBASE_API_SECRET GEMINI_API_KEY ANTHROPIC_API_KEY > "$T/s1" </dev/null
[ $? = 3 ] || fail "keys source exit code (anthropic missing)"
grep -q "COINBASE_API_KEY  set (the keys database: coinbase username)" "$T/s1" || fail "keys source coinbase"
grep -q "GEMINI_API_KEY  set (the keys database: gemini password)" "$T/s1" || fail "keys source gemini"
grep -q "ANTHROPIC_API_KEY  missing: .*oca_keys set anthropic" "$T/s1" || fail "keys source missing"
COINBASE_API_KEY=from-env koca keys source COINBASE_API_KEY </dev/null | grep -q "set (the environment)" || fail "keys source environment first"
# the trade key: its own record, found as the broker code reads it, never handed to keys exec
printf 'username=MADE-UP-TRADE-ID\npassword=MADE-UP-TRADE-SECRET\n' | koca keys set coinbase-trade > /dev/null || fail "keys set coinbase-trade (unlocked by the command)"
koca keys source COINBASE_TRADE_API_KEY COINBASE_TRADE_API_SECRET </dev/null > "$T/s2" || fail "keys source trade key"
grep -q "COINBASE_TRADE_API_KEY  set (the keys database: coinbase-trade username)" "$T/s2" || fail "keys source trade key record"
grep -q "MADE-UP" "$T/s2" && fail "keys source printed a value"
koca keys exec --vars COINBASE_TRADE_API_SECRET -- true </dev/null 2>&1 | grep -q "names a live trading key" || fail "keys exec trade key refused"
koca keys exec -- sh -c 'echo "id=${#COINBASE_API_KEY} secret=${#COINBASE_API_SECRET}"' </dev/null | grep -qx "id=10 secret=14" || fail "keys exec"
"$OCA" keys exec --vars COINBASE_LIVE_SECRET -- true 2>&1 | grep -q "names a live trading key" || fail "keys exec live key refused"
"$OCA" keys exec 2>&1 | grep -q "keys exec \[--vars A,B\] -- PROGRAM ARGS" || fail "keys exec usage"
koca keys kms remove --yes > /dev/null || fail "keys source: unlock remove"
grep -rq "MADE-UP" "$T" --exclude-dir=keys && fail "a key value in a file"
ok "keys source (environment first, then the database; live keys refused); keys exec"

# The KMS / vault / command unlock through the made-up CLIs
koca keys kms status | grep -q "no KMS or vault unlock" || fail "kms status with none"
koca keys kms providers | grep -q "^  azure" || fail "kms providers"
echo wrong-password-1 | koca keys kms setup --provider vault --kv-path secret/oca 2>&1 | grep -q "nothing stored" || fail "kms setup with a wrong password"
[ -e "$T/keys/oca_keys_unlock.json" ] && fail "kms setup saved with a wrong password"
echo $PW | koca keys kms setup --provider aws 2>&1 | grep -q "aws needs --key-id" || fail "kms setup checks its settings"
for P in aws gcp azure vault command; do
  case $P in
    aws) set -- --key-id alias/oca-test --region us-east-1 ;;
    gcp) set -- --key projects/p/locations/global/keyRings/r/cryptoKeys/k ;;
    azure) set -- --vault oca-test --secret oca-keys ;;
    vault) set -- --kv-path secret/oca/keys ;;
    command) printf '%s\n' $PW > "$FAKE_STORE/cmdpw"; set -- --unlock-command "pwcmd --get oca" ;;
  esac
  echo $PW | koca keys kms setup --provider $P "$@" | grep -q "password now comes from $P" || fail "kms setup $P"
  koca keys kms status | grep -q "provider:  $P" || fail "kms status $P"
  koca keys kms test </dev/null | grep -q "$P unlocked" || fail "kms test $P"
  koca keys list </dev/null | grep -q "^coinbase$" || fail "kms: keys list through $P"
  # the engine's key source unlocks through it too
  koca keys source COINBASE_API_SECRET </dev/null | grep -q "set (the keys database: coinbase password)" || fail "kms: key source through $P"
  grep -q "$PW" "$T/keys/oca_keys_unlock.json" && fail "kms: the password in the settings ($P)"
  koca keys kms remove --yes | grep -q "removed" || fail "kms remove $P"
done
grep -q "$PW" "$FAKE_LOG" && fail "kms: the password in a tool's arguments"
ls -A "$T/keys" | grep -q '^\.oca_unlock_' && fail "kms: a temporary file left"
[ "$(stat -c %a "$T/keys")" = 700 ] || fail "kms: keys folder mode"
koca keys --unlock-command "pwcmd --get oca" list </dev/null | grep -q "^coinbase$" || fail "kms: --unlock-command"
echo $PW | koca keys kms setup --provider vault --kv-path secret/oca/keys > /dev/null || fail "kms setup vault again"
echo $PW | koca keys --no-kms list | grep -q "^coinbase$" || fail "kms: --no-kms"
rm -f "$FAKE_STORE"/vault_*
koca keys list </dev/null 2>&1 | grep -q "vault unlock: vault failed.*--no-kms asks for the password" || fail "kms: a failing provider"
koca keys kms remove --yes > /dev/null
ok "keys kms (aws, gcp, azure, vault, command; made-up CLIs)"

# The smart card wiring (a stand-in epdb_auth_tool: the PIN on standard input, never an argument)
export FAKE_PIN=246813
echo $FAKE_PIN | koca keys --smartcard --smartcard-slot 1 --epdb-auth-tool "$FAKES/fake_epdb" list > /dev/null || fail "smartcard list"
grep -q "epdb --non-interactive --quiet --smartcard --smartcard-pin-fd=0 --smartcard-slot=1 --db-list" "$FAKE_LOG" || fail "smartcard arguments"
grep -q "epdb pin-on-stdin" "$FAKE_LOG" || fail "smartcard PIN on standard input"
grep -q "$FAKE_PIN" "$FAKE_LOG" && fail "smartcard PIN in the arguments"
printf '%s\n' $FAKE_PIN | koca keys --smartcard init 2>&1 | grep -q "add a smart card after" || fail "smartcard init refused"
echo $PW | koca keys smartcard add --smartcard-cert-id 02 --epdb-auth-tool "$FAKES/fake_epdb" | grep -q "the smart card has access" || fail "smartcard add"
grep -q "epdb --non-interactive --quiet --password-fd=0 --add-smartcard-cert --smartcard-cert-id=02" "$FAKE_LOG" || fail "smartcard add arguments"
ok "keys smartcard (wiring)"

echo $PW | "$OCA" keys rm gemini --yes | grep -q "removed gemini" || fail "keys rm"
ok "keys rm"
echo "test_keys_cli: all passed"
