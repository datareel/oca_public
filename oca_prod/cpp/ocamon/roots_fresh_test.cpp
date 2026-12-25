// ----------------------------------------------------------- //
// C++ Source Code File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 12/23/2026
// Date Last Modified: 12/23/2026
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
// roots_fresh_test: a core added while a window is open shows up in its core picker with no restart (ocamon
// view_common KeepRootsFresh, personal 12/23/2026): on a scratch root with one dev core, a second core made after the
// picker is built is appended within the refresh, the selection stays, a core's changed run_mode relabels it.
// Needs a display: run it in the headless mutter session (docs/ai/building.md), never on the operator's desktop.
//
//   roots_fresh_test        exit 0 = every check passed
// ----------------------------------------------------------- //
#include <wx/wx.h>

#include <filesystem>
#include <fstream>
#include <iostream>

#include "view_common.h"

using namespace ocamon;
namespace fs = std::filesystem;

static int bad = 0;
static void check(bool ok, const std::string &what) { std::cout << (ok ? "ok   " : "FAIL ") << what << "\n"; if(!ok) bad++; }
static void core(const std::string &main, const std::string &name, const std::string &mode) {
  fs::create_directories(main + "/cores/" + name);
  std::ofstream(main + "/cores/" + name + "/core.json") << "{\"run_mode\": \"" << mode << "\"}\n";
}

class App : public wxApp {
 public:
  bool OnInit() override {
    char tmpl[] = "/tmp/oca_roots_fresh_test_XXXXXX";
    if(!mkdtemp(tmpl)) { std::cout << "FAIL mkdtemp\n"; bad++; return false; }
    main_ = tmpl;
    fs::create_directories(main_ + "/cores");
    std::ofstream(main_ + "/cores/registry.json") << "{\"production\": \"public\", \"cores\": {}}\n";
    core(main_, "one", "virtual");
    frame_ = new wxFrame(nullptr, wxID_ANY, "roots_fresh_test");
    roots_ = DataRoots(main_);
    choice_ = RootChoice(frame_, roots_, "one");
    KeepRootsFresh(frame_, choice_, &roots_, main_, 200);
    check(choice_->GetCount() == 2 && roots_.size() == 2, "at start: production + one");
    core(main_, "two", "virtual");
    core(main_, "one", "replay");
    timer_.Bind(wxEVT_TIMER, [this](wxTimerEvent &) {
      check(choice_->GetCount() == 3 && roots_.size() == 3 && roots_[2].name == "two", "a core made after the picker is appended");
      check(choice_->GetStringSelection() == wxString::FromUTF8(roots_[1].label) && roots_[1].name == "one", "the selection stays on its core");
      check(roots_[1].label.find("replay") != std::string::npos && choice_->GetString(1).Contains("replay"), "a changed run_mode relabels the core");
      frame_->Destroy();
      fs::remove_all(main_);
      ExitMainLoop();
    });
    timer_.StartOnce(1000);
    return true;
  }
  int OnExit() override { std::cout << (bad ? "FAILED " + std::to_string(bad) : std::string("all passed")) << "\n"; return 0; }
  std::string main_;
  wxFrame *frame_ = nullptr;
  wxChoice *choice_ = nullptr;
  std::vector<DataRoot> roots_;
  wxTimer timer_;
};

int main(int argc, char **argv) {
  wxApp::SetInstance(new App());
  wxEntryStart(argc, argv);
  if(wxTheApp->CallOnInit()) wxTheApp->OnRun();
  wxTheApp->OnExit();
  wxEntryCleanup();
  return bad ? 1 : 0;
}
