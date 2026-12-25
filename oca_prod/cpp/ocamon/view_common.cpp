// ----------------------------------------------------------- //
// C++ Source Code File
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
// view_common.cpp: the OCA windows' shared colours, formats, drawing, dialogs, icon and data roots.
// ----------------------------------------------------------- //
#include "view_common.h"

#include <math.h>
#include <cmath>
#include <stdio.h>
#include <sys/stat.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>

#include <wx/artprov.h>
#include <wx/display.h>
#include <wx/iconbndl.h>
#include <wx/mstream.h>
#include <wx/settings.h>
#include <wx/statbmp.h>

#include "oca_env.h"
#include "oca_icon_png.h"
#include "oca_notice_text.h"

namespace ocamon {

namespace fs = std::filesystem;

Palette pal;

void Palette::Load() {
  bool dark = wxSystemSettings::GetAppearance().IsDark();
  if(dark) {
    bg = wxColour(0x12, 0x12, 0x11); surface = wxColour(0x1a, 0x1a, 0x19); surface2 = wxColour(0x23, 0x23, 0x21);
    border = wxColour(0x33, 0x32, 0x2f); text = wxColour(0xf0, 0xef, 0xec); text2 = wxColour(0xc3, 0xc2, 0xb7);
    muted = wxColour(0x8f, 0x8e, 0x86); accent = wxColour(0x2f, 0xc4, 0xbd); up = wxColour(0x4c, 0xc0, 0x4c);
    down = wxColour(0xef, 0x6b, 0x5e); warn = wxColour(0xf0, 0xc0, 0x60); live = wxColour(0xff, 0x3b, 0x30);
    changed = wxColour(0x4a, 0x40, 0x10); bad = wxColour(0x5a, 0x1e, 0x1e);
  } else {
    bg = wxColour(0xf6, 0xf5, 0xf1); surface = wxColour(0xfc, 0xfc, 0xfb); surface2 = wxColour(0xf0, 0xef, 0xea);
    border = wxColour(0xe2, 0xe0, 0xd8); text = wxColour(0x0b, 0x0b, 0x0b); text2 = wxColour(0x52, 0x51, 0x4e);
    muted = wxColour(0x8a, 0x88, 0x80); accent = wxColour(0x12, 0x8f, 0x8a); up = wxColour(0x0b, 0x7a, 0x0b);
    down = wxColour(0xc0, 0x39, 0x2b); warn = wxColour(0x8a, 0x5a, 0x00); live = wxColour(0xd0, 0x10, 0x10);
    changed = wxColour(0xff, 0xf4, 0xce); bad = wxColour(0xff, 0xd6, 0xd6);
  }
}

std::string Fmt(const char *fmt, double v) {
  char buf[64];
  snprintf(buf, sizeof(buf), fmt, v);
  return buf;
}

std::string Money(double v, bool sign) {
  char buf[64];
  double a = fabs(v);
  if(a >= 1000000) snprintf(buf, sizeof(buf), "%s$%.2fM", v < 0 ? "-" : (sign ? "+" : ""), a / 1000000);
  else {
    char digits[48];
    snprintf(digits, sizeof(digits), "%.2f", a);
    std::string d = digits, grouped;
    size_t dot = d.find('.');
    std::string whole = d.substr(0, dot);
    for(size_t i = 0; i < whole.length(); i++) {
      grouped += whole[i];
      size_t left = whole.length() - i - 1;
      if(left > 0 && left % 3 == 0) grouped += ',';
    }
    snprintf(buf, sizeof(buf), "%s$%s%s", v < 0 && a >= 0.005 ? "-" : (sign && v >= 0.005 ? "+" : ""), grouped.c_str(), d.substr(dot).c_str());
  }
  return buf;
}

std::string Qty(double q) {
  if(std::isnan(q)) return "-";
  if(q >= 1000) {
    char d[48];
    snprintf(d, sizeof(d), "%.0f", std::round(q));
    std::string w = d, out;
    for(size_t i = 0; i < w.size(); i++) { out += w[i]; size_t left = w.size() - i - 1; if(left && left % 3 == 0) out += ','; }
    return out;
  }
  char b[48];
  snprintf(b, sizeof(b), "%.6g", q);
  return b;
}

std::string Price(double v) {
  if(std::isnan(v)) return "-";
  char b[48];
  if(v >= 100) snprintf(b, sizeof(b), "%.2f", v);
  else if(v >= 1) snprintf(b, sizeof(b), "%.4f", v);
  else if(v <= 0) snprintf(b, sizeof(b), "%g", v);
  else snprintf(b, sizeof(b), "%.*f", std::min(12, 4 + (int)std::ceil(-std::log10(v))), v);
  return b;
}

double JNum(const json &j, const char *key, double dflt) {
  if(!j.is_object()) return dflt;
  auto it = j.find(key);
  if(it == j.end() || !it->is_number()) return dflt;
  return it->get<double>();
}

std::string JStr(const json &j, const char *key) {
  if(!j.is_object()) return "";
  auto it = j.find(key);
  if(it == j.end() || it->is_null()) return "";
  if(it->is_string()) return it->get<std::string>();
  return it->dump();
}

void OpenSize(wxTopLevelWindow *w, const wxSize &want) {
  w->Layout();
  wxSize best = w->GetBestSize();
  wxSize size(std::max(best.x, want.x), std::max(best.y, want.y));
  int d = wxDisplay::GetFromWindow(w);
  wxRect area = wxDisplay(d == wxNOT_FOUND ? 0 : (unsigned)d).GetClientArea();
  if(size.x >= area.width - 20 || size.y >= area.height - 20) {
    w->SetSize(area.GetSize());
    w->Maximize();
  } else {
    w->SetSize(size);
    w->Centre();
  }
}

wxFont UiFont(double points, bool bold) {
  wxFont f = wxSystemSettings::GetFont(wxSYS_DEFAULT_GUI_FONT);
  f.SetFractionalPointSize(points);
  if(bold) f.SetWeight(wxFONTWEIGHT_BOLD);
  return f;
}

void Text(wxDC &dc, const std::string &s, int x, int y, const wxColour &c, const wxFont &f) {
  dc.SetFont(f);
  dc.SetTextForeground(c);
  dc.DrawText(wxString::FromUTF8(s), x, y);
}

int TextWidth(wxDC &dc, const std::string &s, const wxFont &f) {
  dc.SetFont(f);
  return dc.GetTextExtent(wxString::FromUTF8(s)).GetWidth();
}

std::string Fit(wxDC &dc, const std::string &s, int width, const wxFont &f) {
  if(TextWidth(dc, s, f) <= width) return s;
  std::string t = s;
  while(!t.empty() && TextWidth(dc, t + "...", f) > width) t.pop_back();
  return t + "...";
}

void Pill(wxDC &dc, const std::string &s, int x, int y, const wxColour &c, const wxFont &f) {
  int w = TextWidth(dc, s, f) + 14, h = dc.GetCharHeight() + 4;
  dc.SetPen(wxPen(c, 1));
  dc.SetBrush(wxBrush(wxColour(c.Red(), c.Green(), c.Blue(), 40)));
  dc.DrawRoundedRectangle(x, y, w, h, h / 2.0);
  Text(dc, s, x + 7, y + 2, c, f);
}

void Card(wxDC &dc, int x, int y, int w, int h, const std::string &label, const std::string &value,
          const wxColour &value_colour, const std::vector<std::string> &lines, const wxColour &frame) {
  dc.SetPen(wxPen(frame, frame == pal.border ? 1 : 2));
  dc.SetBrush(wxBrush(pal.surface));
  dc.DrawRoundedRectangle(x, y, w, h, 8);
  wxFont small = UiFont(8.5), big = UiFont(13, true), body = UiFont(8.5);
  Text(dc, Fit(dc, label, w - 20, small), x + 10, y + 6, pal.muted, small);
  Text(dc, Fit(dc, value, w - 20, big), x + 10, y + 20, value_colour, big);
  int ly = y + 46;
  for(const std::string &l : lines) {
    if(ly + 14 > y + h) break;
    Text(dc, Fit(dc, l, w - 20, body), x + 10, ly, pal.text2, body);
    ly += 15;
  }
}

static int ShowMessage(wxWindow *parent, const wxString &title, const wxString &text, const wxString &yes,
                       const wxString &no, MsgKind kind, const wxColour &yes_colour, std::string *answer = nullptr) {
  wxDialog dlg(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER);
  wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
  wxBoxSizer *head = new wxBoxSizer(wxHORIZONTAL);
  const char *art = kind == MsgKind::error ? wxART_ERROR : (kind == MsgKind::warning ? wxART_WARNING : wxART_INFORMATION);
  head->Add(new wxStaticBitmap(&dlg, wxID_ANY, wxArtProvider::GetBitmapBundle(art, wxART_MESSAGE_BOX)), 0,
            wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
  wxStaticText *heading = new wxStaticText(&dlg, wxID_ANY, title);
  heading->SetFont(UiFont(12, true));
  head->Add(heading, 0, wxALIGN_CENTER_VERTICAL);
  top->Add(head, 0, wxALL, 14);
  wxTextCtrl *body = new wxTextCtrl(&dlg, wxID_ANY, text, wxDefaultPosition, wxDefaultSize,
                                    wxTE_MULTILINE | wxTE_READONLY | wxTE_WORDWRAP | wxBORDER_NONE);
  body->SetBackgroundColour(dlg.GetBackgroundColour());
  body->SetFont(UiFont(10.5));
  int d = wxDisplay::GetFromWindow(parent ? parent : &dlg);
  wxRect area = wxDisplay(d == wxNOT_FOUND ? 0 : (unsigned)d).GetClientArea();
  int cw = body->GetCharWidth(), ch = body->GetCharHeight();
  int width = std::min(area.width * 8 / 10, std::max(560, cw * 72));
  int per_line = std::max(20, (width - 40) / std::max(1, cw) * 8 / 10), lines = 0;
  for(const wxString &para : wxSplit(text, '\n', 0)) lines += 1 + (int)para.length() / per_line;
  int height = std::min(area.height * 6 / 10, (lines + 1) * (ch + ch / 6));
  body->SetMinSize(wxSize(width, height));
  top->Add(body, 1, wxEXPAND | wxLEFT | wxRIGHT, 14);
  wxTextCtrl *field = nullptr;
  if(answer) {
    field = new wxTextCtrl(&dlg, wxID_ANY, "", wxDefaultPosition, wxSize(width, -1));
    top->Add(field, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 14);
  }
  wxBoxSizer *buttons = new wxBoxSizer(wxHORIZONTAL);
  buttons->AddStretchSpacer(1);
  wxButton *no_b = new wxButton(&dlg, wxID_NO, no.empty() ? wxString("OK") : no);
  buttons->Add(no_b, 0, wxLEFT, 8);
  if(!yes.empty()) {
    wxButton *yes_b = new wxButton(&dlg, wxID_YES, yes);
    if(yes_colour.IsOk()) { yes_b->SetBackgroundColour(yes_colour); yes_b->SetForegroundColour(*wxWHITE); }
    buttons->Add(yes_b, 0, wxLEFT, 8);
    yes_b->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent &) { dlg.EndModal(wxID_YES); });
  }
  no_b->Bind(wxEVT_BUTTON, [&dlg](wxCommandEvent &) { dlg.EndModal(wxID_NO); });
  top->Add(buttons, 0, wxEXPAND | wxALL, 14);
  dlg.SetEscapeId(wxID_NO);
  dlg.SetAffirmativeId(wxID_NO);   // Enter never saves or sends
  dlg.SetSizerAndFit(top);
  if(field) field->SetFocus(); else { no_b->SetDefault(); no_b->SetFocus(); }
  dlg.CentreOnParent();
  int rc = dlg.ShowModal();
  if(answer) *answer = rc == wxID_YES ? field->GetValue().utf8_string() : std::string();
  return rc;
}

bool Ask(wxWindow *parent, const wxString &title, const wxString &text, const wxString &yes, const wxString &no,
         MsgKind kind, const wxColour &yes_colour) {
  return ShowMessage(parent, title, text, yes, no, kind, yes_colour) == wxID_YES;
}

void Tell(wxWindow *parent, const wxString &title, const wxString &text, MsgKind kind) {
  ShowMessage(parent, title, text, "", "OK", kind, wxNullColour);
}

std::string AskText(wxWindow *parent, const wxString &title, const wxString &text, const wxString &ok) {
  std::string s;
  if(ShowMessage(parent, title, text, ok, "Cancel", MsgKind::info, wxNullColour, &s) != wxID_YES) return "";
  while(!s.empty() && isspace((unsigned char)s.back())) s.pop_back();
  while(!s.empty() && isspace((unsigned char)s.front())) s.erase(s.begin());
  return s;
}

void SetOcaIcons(wxTopLevelWindow *win) {
  if(!wxImage::FindHandler(wxBITMAP_TYPE_PNG)) wxImage::AddHandler(new wxPNGHandler);
  wxIconBundle icons;
  for(const IconPng &png : OCA_ICON_PNGS) {
    wxMemoryInputStream in(png.data, png.size);
    wxImage img(in, wxBITMAP_TYPE_PNG);
    if(!img.IsOk()) continue;
    wxIcon icon;
    icon.CopyFromBitmap(wxBitmap(img));
    icons.AddIcon(icon);
  }
  if(!icons.IsEmpty()) win->SetIcons(icons);
}

void AddOcaHelpMenu(wxFrame *frame) {
  wxMenuBar *bar = frame->GetMenuBar();
  if(!bar) {
    bar = new wxMenuBar;
    frame->SetMenuBar(bar);
  }
  wxMenu *help = new wxMenu;
  const int legal_id = wxWindow::NewControlId();
  help->Append(legal_id, "&Legal Notices", "The license (GNU GPL v3 or later) and its additional terms");
  help->Append(wxID_ABOUT, "&About OCA", "Version and copyright");
  bar->Append(help, "&Help");
  frame->Bind(wxEVT_MENU, [frame](wxCommandEvent &) {
    Tell(frame, "OCA legal notices", wxString::FromUTF8(OCA_NOTICE_TEXT));
  }, legal_id);
  frame->Bind(wxEVT_MENU, [frame](wxCommandEvent &) {
    Tell(frame, "About OCA",
         wxString::FromUTF8(std::string("Open Crypto Analysis (OCA), part of ocacore\n") + "oca_prod version " +
                            OCA_VERSION_TEXT + "\n" +
                            "Copyright (C) 2022-2026 DataReel Software Development\n\n"
                            "This program is free software under the GNU General Public License version 3 or (at "
                            "your option) any later version, with the additional terms in NOTICE (Help > Legal "
                            "Notices). It comes with NO WARRANTY. The full license is in the LICENSE file and at "
                            "https://www.gnu.org/licenses/gpl-3.0.html.\n\n"
                            "NOT FINANCIAL ADVICE: for data analysis only."));
  }, wxID_ABOUT);
}

std::string MainRoot() { return oca::load_env().data; }

std::vector<DataRoot> DataRoots(const std::string &main_root) {
  std::vector<DataRoot> out;
  json reg = ReadJson(main_root + "/cores/registry.json");
  std::string prod = reg.is_object() ? reg.value("production", "public") : "public";
  DataRoot p;
  p.name = prod; p.root = main_root; p.production = true;
  p.label = "production: " + prod + " (" + main_root + ")";
  out.push_back(p);
  std::error_code ec;
  std::vector<std::string> names;
  for(auto &e : fs::directory_iterator(main_root + "/cores", ec))
    if(e.is_directory() && fs::exists(e.path() / "core.json")) names.push_back(e.path().filename().string());
  std::sort(names.begin(), names.end());
  for(auto &n : names) {
    if(n == prod) continue;
    json c = ReadJson(main_root + "/cores/" + n + "/core.json");
    DataRoot d;
    d.name = n; d.root = main_root + "/cores/" + n;
    d.label = "dev core " + n + " (" + (c.is_object() ? c.value("run_mode", "virtual") : std::string("virtual")) + ")";
    out.push_back(d);
  }
  return out;
}

wxChoice *RootChoice(wxWindow *parent, const std::vector<DataRoot> &roots, const std::string &current) {
  wxChoice *c = new wxChoice(parent, wxID_ANY);
  for(size_t i = 0; i < roots.size(); i++) {
    c->Append(wxString::FromUTF8(roots[i].label));
    if(roots[i].name == current || (current.empty() && roots[i].production)) c->SetSelection((int)i);
  }
  if(c->GetSelection() < 0) c->SetSelection(0);
  c->SetToolTip("Production runs on the main data root; each dev core has its own settings, trading and runs "
                "(virtual: a simulated account)");
  return c;
}

namespace {
struct RootsTimer : wxTimer {
  wxChoice *choice;
  std::vector<DataRoot> *roots;
  std::string main_root;
  void Notify() override {
    for(auto &d : DataRoots(main_root)) {
      size_t i = 0;
      while(i < roots->size() && (*roots)[i].name != d.name) i++;
      if(i == roots->size()) { roots->push_back(d); choice->Append(wxString::FromUTF8(d.label)); }
      else if((*roots)[i].label != d.label && (*roots)[i].production == d.production) {
        (*roots)[i].label = d.label;
        choice->SetString((unsigned)i, wxString::FromUTF8(d.label));
      }
    }
  }
};
}  // namespace

void KeepRootsFresh(wxWindow *owner, wxChoice *choice, std::vector<DataRoot> *roots, const std::string &main_root, int every_ms) {
  RootsTimer *t = new RootsTimer();
  t->choice = choice; t->roots = roots; t->main_root = main_root;
  t->Start(every_ms);
  owner->Bind(wxEVT_DESTROY, [owner, t](wxWindowDestroyEvent &e) {
    if(e.GetEventObject() == owner) { t->Stop(); delete t; }
    e.Skip();
  });
}

std::string ReadText(const std::string &path) {
  std::ifstream in(path);
  if(!in) return "";
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

json ReadJson(const std::string &path) {
  std::string t = ReadText(path);
  if(t.empty()) return json();
  try { return json::parse(t); } catch(...) { return json(); }
}

long long FileAge(const std::string &path, long long now) {
  struct stat st;
  if(stat(path.c_str(), &st) != 0) return -1;
  return now - (long long)st.st_mtime;
}

}  // namespace ocamon
