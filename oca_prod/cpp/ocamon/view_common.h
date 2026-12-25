// ----------------------------------------------------------- //
// C++ Header File
// C++ Compiler Used: GNU
// Produced By: DataReel Software Development Team
// File Creation Date: 11/20/2026
// Date Last Modified: 11/20/2026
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
// view_common.h: colours, number formats, drawing helpers and dialogs shared by the OCA windows (static wx 3.3.4;
// OSA's osamon/view_common carried over), and the data roots a window can show (production, each dev core).
// ----------------------------------------------------------- //
#ifndef __OCAMON_VIEW_COMMON_H__
#define __OCAMON_VIEW_COMMON_H__

#include <wx/wx.h>

#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace ocamon {

using json = nlohmann::json;

// Colours, light or dark with the desktop (pal.Load() once at start)
struct Palette {
  wxColour bg, surface, surface2, border, text, text2, muted, accent, up, down, warn, live, changed, bad;
  void Load();
};
extern Palette pal;

// Numbers
std::string Fmt(const char *fmt, double v);       // printf of one number
std::string Money(double v, bool sign = false);   // $1,234.56, $1.23M, with + when sign
std::string Qty(double q);                        // 1,754,379,125 / 25.5: never an exponent
std::string Price(double v);                      // 0.0000033800 / 0.04312 / 58,493.42: 4 significant digits at least
double JNum(const json &j, const char *key, double dflt = 0);
std::string JStr(const json &j, const char *key);

// A window's first size: what it needs (at least `want`), within its screen, centred
void OpenSize(wxTopLevelWindow *w, const wxSize &want);

// Drawing
wxFont UiFont(double points, bool bold = false);
void Text(wxDC &dc, const std::string &s, int x, int y, const wxColour &c, const wxFont &f);
int TextWidth(wxDC &dc, const std::string &s, const wxFont &f);
std::string Fit(wxDC &dc, const std::string &s, int width, const wxFont &f);   // cut with "..."
void Pill(wxDC &dc, const std::string &s, int x, int y, const wxColour &c, const wxFont &f);
// A card: label, big value, small lines; frame pal.border for a plain card
void Card(wxDC &dc, int x, int y, int w, int h, const std::string &label, const std::string &value,
          const wxColour &value_colour, const std::vector<std::string> &lines, const wxColour &frame);

// Messages in OCA's own dialog (wraps and scrolls; the GTK message box cuts text off at a large desktop font).
// Ask: true for the yes button; no is the default (Enter and Esc pick it). AskText: a typed answer ("" = cancelled).
enum class MsgKind { info, warning, error };
bool Ask(wxWindow *parent, const wxString &title, const wxString &text, const wxString &yes,
         const wxString &no = "Cancel", MsgKind kind = MsgKind::warning, const wxColour &yes_colour = wxNullColour);
void Tell(wxWindow *parent, const wxString &title, const wxString &text, MsgKind kind = MsgKind::info);
std::string AskText(wxWindow *parent, const wxString &title, const wxString &text, const wxString &ok = "Save");

// The OCA coin icon on a frame's title bar and task bar entry
void SetOcaIcons(wxTopLevelWindow *win);

// A Help menu on a frame's menu bar (made when it has none): "Legal Notices" shows NOTICE (the GNU GPL v3 or later
// with its section 7 terms; not financial advice), "About OCA" the version and copyright. GPL v3 section 5(d) and
// NOTICE 7(b): every OCA window shows the legal notices.
void AddOcaHelpMenu(wxFrame *frame);

// The data roots a window can show: production ($OCA_DATA, the registry's production core) first, then each dev
// core (cores/<name>/ with a core.json). label: "production (~/oca_data)", "dev (virtual)".
struct DataRoot {
  std::string name, root, label;
  bool production = false;
};
std::string MainRoot();                       // $OCA_DATA, else oca.env's root (oca_env.h)
std::vector<DataRoot> DataRoots(const std::string &main_root);
wxChoice *RootChoice(wxWindow *parent, const std::vector<DataRoot> &roots, const std::string &current);
// A core added while the window is open shows up in its picker with no restart (owner 12/23/2026): every 30 s the roots
// are read again; a new core is appended to *roots and the choice, a core's label follows its core.json. The selection
// and the indexes already in *roots never change (a core whose folder went stays listed until the window closes).
void KeepRootsFresh(wxWindow *owner, wxChoice *choice, std::vector<DataRoot> *roots, const std::string &main_root, int every_ms = 30000);

// Small file helpers
std::string ReadText(const std::string &path);           // "" when missing
json ReadJson(const std::string &path);                  // null when missing or bad
long long FileAge(const std::string &path, long long now);   // seconds since the file changed, -1 when missing

}  // namespace ocamon

#endif  // __OCAMON_VIEW_COMMON_H__
