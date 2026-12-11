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
// `oca_keys`: OCA's encrypted key store (keystore.h), its unlock methods and the KMS / vault / command unlock
// (unlock.h). docs/keys.md is the guide.
//
//   oca_keys init|list|set NAME|rm NAME|check [NAME...]|info|path|source [VAR...]
//   oca_keys exec [--vars A,B] -- PROGRAM ARGS   (PROGRAM with those keys in its environment only)
//   oca_keys kms setup --provider aws|gcp|azure|vault|command ... | status | test | remove | providers
//   oca_keys smartcard add [--smartcard-cert-id ID] [--smartcard-slot N] [--smartcard-provider MODULE]
//   options: --keys-db FILE, --key-file FILE | --rsa-key [--rsa-passphrase-file FILE] |
//            --smartcard [...] | --unlock-command "PROGRAM ARGS", --no-kms, --epdb-auth-tool PATH, --yes
// ----------------------------------------------------------- //
#ifndef OCA_KEYS_KEYS_CMD_H
#define OCA_KEYS_KEYS_CMD_H

namespace oca {

// argv[1] is "keys"
int keys_command(int argc, char **argv);

}  // namespace oca

#endif  // OCA_KEYS_KEYS_CMD_H
