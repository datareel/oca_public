// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/10/2026
// Date Last Modified: 12/10/2026
// Copyright (c) 2001-2026 DataReel Software Development
// ----------------------------------------------------------- //
/*
This program is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version, with the additional terms in the
NOTICE file.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program. If not, see <https://www.gnu.org/licenses/>.

NOT FINANCIAL ADVICE: for data analysis only; see NOTICE.
*/
// SPDX-License-Identifier: GPL-3.0-or-later
// Where OCA's keys come from (secret()), in order:
//   1. the environment: a secrets loader the node runs (drsecrets.sh, a person's `read -rs`) put the key there;
//   2. OCA's encrypted key store (keystore.h, `oca_keys`, the default), opened once a process and unlocked by
//      a. OCA_KEYS_KEY_FILE (an EPDB key file), OCA_KEYS_RSA=1 (the user's EPDB RSA key;
//         OCA_KEYS_RSA_PASSPHRASE_FILE when it has one), or OCA_KEYS_SMARTCARD=1 (the PIN at a terminal),
//      b. else the saved KMS / vault / command settings (`oca_keys kms setup`, unlock.h),
//      c. else the password, asked with no echo when a person runs the command at a terminal.
//
// Never a plain text key file. secret() (data, news and AI model keys) never returns a trading key: a name that
// marks a live or trading key is refused before anything is read (is_live_key_name); the Coinbase trade key is read
// only by the broker code, through live_key() (cpp/oca_apis/cdp_auth.h).
//
// The store's records (record_for): COINBASE_API_KEY / COINBASE_API_SECRET are the coinbase record's username /
// password (the view key: the key name and its private key), COINBASE_TRADE_API_KEY / COINBASE_TRADE_API_SECRET the
// coinbase-trade record's (the trade key: View + Trade only, transfers off); any other NAME is the record named by NAME in lower case without its _API_KEY / _KEY / _TOKEN ending
// (ANTHROPIC_API_KEY -> anthropic, GEMINI_API_KEY -> gemini), its password field.
// ----------------------------------------------------------- //
#ifndef OCA_KEYS_KEY_SOURCE_H
#define OCA_KEYS_KEY_SOURCE_H

#include <string>

namespace oca {
namespace keys {

// True when an environment variable name marks a live or trading account's key (LIVE, TRADE, TRADING, a broker's
// name, BROKER): OCA never accepts one
bool is_live_key_name(const std::string &env_name);

// The keys database: $OCA_KEYS_DB, else ~/.config/oca/keys/oca_keys.ehd
std::string default_keys_db();

// The store record and field that hold an environment variable's key (false: not a name a record can have)
bool record_for(const std::string &env_name, std::string &record, std::string &field);

// A key, in memory only ("" when absent or refused; why says which, never a value). Always refuses a live key.
std::string secret(const std::string &env_name, std::string *why = nullptr);

// A live trading key, for the broker code only (owner 12/10/2026: OCA may accept live keys for the user's own
// account, from the encrypted store or the environment only): the environment, then the encrypted store, as secret(),
// without the live name refusal. Never a plain text key file. Reading a key sends no order: the broker code's live
// switch (off by default, a typed confirm to turn on), its limits, throttles and kill switch decide that.
std::string live_key(const std::string &env_name, std::string *why = nullptr);

// The command line allows the password prompt (a person at a terminal); libraries and tests never prompt
void allow_password_prompt(bool allow);

// Forget the opened store and every value read (tests; a new unlock on the next secret())
void reset_key_source();

}  // namespace keys
}  // namespace oca

#endif  // OCA_KEYS_KEY_SOURCE_H
