// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/25/2026
// Date Last Modified: 11/25/2026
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
// ----------------------------------------------------------- //
// oca_journal_app: The OCA trading journal: the trader's trades, fills and lessons, the refusals, missed wins and loss reviews, day by day (native wxWidgets, static wx 3.3.4; oca_public python/oca_monitor/journal_app.py's twin).
// Read only. The records are ocamon/records_model.h, the window ocamon/records_window.h.
//
//   oca_journal_app [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--days N] [--dump]
// ----------------------------------------------------------- //
#include "records_window.h"

class App : public ocamon::records::RecordsApp {
 public:
  App() : RecordsApp("journal", "oca_journal_app", "OCA journal") {}
};

wxIMPLEMENT_APP(App);
