// ----------------------------------------------------------- //
// C++ Header File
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
// records_window.h: the window of the OCA journal, picks and news learning (native wxWidgets, static wx 3.3.4;
// oca_public python/oca_monitor/records_app.py's twin): a header line and one sortable table a tab, for production
// or a dev core, a trading mode and a day (with the days before it). Re-read every 60 seconds. Read only.
// oca_journal_app, oca_picks_app and oca_learn are its three programs (RecordsMain).
// ----------------------------------------------------------- //
#ifndef __OCAMON_RECORDS_WINDOW_H__
#define __OCAMON_RECORDS_WINDOW_H__

#include <wx/wx.h>
#include <wx/listctrl.h>
#include <wx/notebook.h>
#include <wx/spinctrl.h>

#include <iostream>

#include "records_model.h"
#include "view_common.h"

namespace ocamon {
namespace records {

struct Loaded {
  std::string head;
  Journal j;
  Picks p;
  Learning l;
  std::vector<Table> tables;
};

inline std::string TodayEt() { return oca::clock::to_et((int64_t)time(nullptr)).date(); }

// kind: journal, picks, learn
inline void Load(const std::string &kind, const std::string &root, const std::string &mode, const std::string &day, int days, Loaded &L) {
  if(kind == "journal") {
    L.j = journal(root, mode, day, days);
    L.head = journal_head(root, mode, day_list(day, days), L.j);
    L.tables = journal_tables(L.j);
  } else if(kind == "picks") {
    L.p = picks(root, mode, day);
    L.head = picks_head(root, mode, day, L.p);
    L.tables = picks_tables(L.p);
  } else {
    L.l = learning(root, day, days);
    L.head = learning_head(root, day_list(day, days), L.l);
    L.tables = learning_tables(L.l);
  }
}

class RecordsFrame : public wxFrame {
 public:
  RecordsFrame(const std::string &kind, const std::string &title, const std::string &main_root, const std::string &core,
               const std::string &mode, const std::string &day, int days)
      : wxFrame(nullptr, wxID_ANY, wxString::FromUTF8(title)), kind_(kind), title_(title), timer_(this) {
    SetOcaIcons(this);
    AddOcaHelpMenu(this);
    wxPanel *p = new wxPanel(this);
    p->SetBackgroundColour(pal.bg);
    wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *bar = new wxBoxSizer(wxHORIZONTAL);
    wxStaticText *t = new wxStaticText(p, wxID_ANY, wxString::FromUTF8(title));
    t->SetFont(UiFont(13, true));
    bar->Add(t, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    roots_ = DataRoots(main_root);
    root_ = RootChoice(p, roots_, core);
    KeepRootsFresh(this, root_, &roots_, main_root);
    bar->Add(root_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    mode_ = new wxChoice(p, wxID_ANY);
    for(const char *m : {"virtual", "virtual_futures", "virtual_tam", "virtual_fam", "live_preview", "live"}) mode_->Append(m);
    int mi = mode_->FindString(wxString::FromUTF8(mode.empty() ? "virtual" : mode));
    mode_->SetSelection(mi >= 0 ? mi : 0);
    if(kind != "learn") {
      bar->Add(new wxStaticText(p, wxID_ANY, "Mode"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
      bar->Add(mode_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    } else mode_->Hide();
    bar->Add(new wxStaticText(p, wxID_ANY, "Day"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    day_ = new wxTextCtrl(p, wxID_ANY, wxString::FromUTF8(day), wxDefaultPosition, wxSize(120, -1), wxTE_PROCESS_ENTER);
    bar->Add(day_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    days_ = new wxSpinCtrl(p, wxID_ANY, std::to_string(days), wxDefaultPosition, wxSize(80, -1), wxSP_ARROW_KEYS, 1, 90, days);
    if(kind != "picks") {
      bar->Add(new wxStaticText(p, wxID_ANY, "Days"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
      bar->Add(days_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    } else days_->Hide();
    wxButton *today = new wxButton(p, wxID_ANY, "Today");
    bar->Add(today, 0, wxALIGN_CENTER_VERTICAL);
    top->Add(bar, 0, wxEXPAND | wxALL, 8);
    head_ = new wxStaticText(p, wxID_ANY, "");
    head_->SetFont(UiFont(10));
    top->Add(head_, 0, wxEXPAND | wxLEFT | wxRIGHT, 10);
    nb_ = new wxNotebook(p, wxID_ANY);
    Load(kind_, Root(), Mode(), day, days, data_);
    for(auto &tb : data_.tables) {
      wxListCtrl *l = new wxListCtrl(nb_, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
      for(size_t i = 0; i < tb.cols.size(); i++) l->InsertColumn((long)i, wxString::FromUTF8(tb.cols[i].first), wxLIST_FORMAT_LEFT, tb.cols[i].second);
      size_t li = lists_.size();
      l->Bind(wxEVT_LIST_COL_CLICK, [this, li](wxListEvent &e) {
        int c = e.GetColumn();
        asc_[li] = sort_[li] == c ? !asc_[li] : true;
        sort_[li] = c;
        Fill(li);
      });
      lists_.push_back(l);
      sort_.push_back(-1);
      asc_.push_back(true);
      nb_->AddPage(l, wxString::FromUTF8(tb.name));
    }
    top->Add(nb_, 1, wxEXPAND | wxALL, 6);
    p->SetSizer(top);
    root_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { Reload(); });
    mode_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { Reload(); });
    day_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent &) { Reload(); });
    days_->Bind(wxEVT_SPINCTRL, [this](wxSpinEvent &) { Reload(); });
    today->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { day_->ChangeValue(TodayEt()); Reload(); });
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) { Reload(); });
    timer_.Start(60000);
    OpenSize(this, wxSize(1500, 900));
    Reload();
  }

 private:
  std::string kind_, title_;
  std::vector<DataRoot> roots_;
  wxChoice *root_, *mode_;
  wxTextCtrl *day_;
  wxSpinCtrl *days_;
  wxStaticText *head_;
  wxNotebook *nb_;
  std::vector<wxListCtrl *> lists_;
  std::vector<int> sort_;
  std::vector<bool> asc_;
  wxTimer timer_;
  Loaded data_;

  std::string Root() { return roots_[std::max(0, root_->GetSelection())].root; }
  std::string Mode() { return mode_->GetStringSelection().utf8_string(); }

  void Fill(size_t li) {
    const Table &tb = data_.tables[li];
    std::vector<size_t> idx(tb.rows->size());
    for(size_t i = 0; i < idx.size(); i++) idx[i] = i;
    int c = sort_[li];
    if(c >= 0) {
      bool asc = asc_[li];
      std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
        auto key = [](const std::string &s, double &d) {
          std::string t;
          for(char ch : s) if(ch != '$' && ch != ',' && ch != '%' && ch != '+') t += ch;
          char *end;
          d = strtod(t.c_str(), &end);
          return !t.empty() && *end == 0;
        };
        const std::string &x = (*tb.rows)[a][c], &y = (*tb.rows)[b][c];
        double dx, dy;
        bool nx = key(x, dx), ny = key(y, dy);
        bool lt = nx && ny ? dx < dy : nx != ny ? nx : x < y;
        bool gt = nx && ny ? dx > dy : nx != ny ? ny : x > y;
        return asc ? lt : gt;
      });
    }
    wxListCtrl *l = lists_[li];
    l->Freeze();
    l->DeleteAllItems();
    for(size_t r = 0; r < idx.size(); r++) {
      const auto &row = (*tb.rows)[idx[r]];
      long i = l->InsertItem((long)r, wxString::FromUTF8(row.empty() ? "" : row[0]));
      for(size_t k = 1; k < row.size(); k++) l->SetItem(i, (long)k, wxString::FromUTF8(row[k]));
      wxColour col;
      if(kind_ == "journal" && tb.name == "Trades") col = row[4] == "Win" ? pal.up : row[4] == "Loss" ? pal.down : wxNullColour;
      else if(kind_ == "learn" && tb.name == "Moves") col = row[8] == "yes" ? pal.up : pal.muted;
      else if(kind_ == "picks" && tb.name == "Picks")
        col = row[10] == "held" ? pal.up : row[10] == "placed" ? pal.accent : row[10].rfind("refused", 0) == 0 ? pal.muted : wxNullColour;
      if(col.IsOk()) l->SetItemTextColour(i, col);
    }
    l->Thaw();
    nb_->SetPageText(li, wxString::FromUTF8(tb.name + " (" + std::to_string(tb.rows->size()) + ")"));
  }

  void Reload() {
    std::string day = day_->GetValue().utf8_string();
    while(!day.empty() && isspace((unsigned char)day.back())) day.pop_back();
    if(day.size() != 10 || day[4] != '-' || day[7] != '-') { head_->SetLabel("The day is YYYY-MM-DD."); head_->SetForegroundColour(pal.down); return; }
    try { Load(kind_, Root(), Mode(), day, kind_ == "picks" ? 1 : days_->GetValue(), data_); }
    catch(...) { head_->SetLabel("The day is YYYY-MM-DD."); head_->SetForegroundColour(pal.down); return; }
    head_->SetLabel(wxString::FromUTF8(data_.head));
    head_->SetForegroundColour(pal.text);
    for(size_t i = 0; i < lists_.size() && i < data_.tables.size(); i++) Fill(i);
    SetTitle(wxString::FromUTF8(title_ + ": " + roots_[std::max(0, root_->GetSelection())].label + " " + day));
    Layout();
  }
};

// The three programs' main: [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--days N] [--dump]
class RecordsApp : public wxApp {
 public:
  RecordsApp(const std::string &kind, const std::string &prog, const std::string &title) : kind_(kind), prog_(prog), title_(title) {}
  bool OnInit() override {
    std::string data, core, mode = "virtual", day, ds;
    bool dump = false;
    for(int i = 1; i < argc; i++) {
      std::string a = argv[i].utf8_string();
      auto val = [&](const char *name, std::string &out) {
        std::string n = std::string("--") + name;
        if(a == n && i + 1 < argc) { out = argv[++i].utf8_string(); return true; }
        if(a.rfind(n + "=", 0) == 0) { out = a.substr(n.size() + 1); return true; }
        return false;
      };
      if(val("data", data) || val("core", core) || val("mode", mode) || val("day", day) || val("days", ds)) continue;
      if(a == "--dump") dump = true;
      else if(a == "--help" || a == "-h") {
        printf("usage: %s [--data DIR] [--core NAME] [--mode MODE] [--day YYYY-MM-DD] [--days N] [--dump]\n", prog_.c_str());
        return false;
      }
    }
    if(data.empty()) data = MainRoot();
    if(day.empty()) day = TodayEt();
    int days = ds.empty() ? (kind_ == "picks" ? 1 : 7) : atoi(ds.c_str());
    pal.Load();
    if(dump) {
      std::string root = data;
      for(auto &d : DataRoots(data)) if(d.name == core) root = d.root;
      Loaded L;
      Load(kind_, root, mode, day, days, L);
      std::cout << tables_text(L.head, L.tables);
      return false;
    }
    SetAppName(wxString::FromUTF8(prog_));
    (new RecordsFrame(kind_, title_, data, core, mode, day, days))->Show();
    return true;
  }

 private:
  std::string kind_, prog_, title_;
};

}  // namespace records
}  // namespace ocamon

#endif  // __OCAMON_RECORDS_WINDOW_H__
