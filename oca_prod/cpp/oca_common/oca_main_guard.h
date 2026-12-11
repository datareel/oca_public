// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/21/2026
// Date Last Modified: 11/21/2026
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
// oca_main_guard.h: an exception that leaves main() (or any thread) ends the program with ONE line on stderr and
// exit code 70, never an abort with a core dump (review 11/21 S13). Included once by each program's main file; the
// handler is set before main runs. Header only.
// ----------------------------------------------------------- //
#ifndef __OCA_MAIN_GUARD_H__
#define __OCA_MAIN_GUARD_H__

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <unistd.h>

namespace oca {
namespace main_guard {

[[noreturn]] inline void on_terminate() {
  const char *what = "unknown exception";
  std::exception_ptr p = std::current_exception();
  if(p) {
    try { std::rethrow_exception(p); }
    catch(const std::exception &e) { what = e.what(); }
    catch(...) {}
  } else what = "std::terminate called without an exception";
  fprintf(stderr, "ERROR - %s: uncaught: %s\n", program_invocation_short_name, what);
  fflush(stderr);
  _exit(70);
}

struct Install { Install() { std::set_terminate(on_terminate); } };
inline Install install;

}  // namespace main_guard
}  // namespace oca

#endif  // __OCA_MAIN_GUARD_H__
