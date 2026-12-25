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
// oca_models: the OCA model outputs in one window (native wxWidgets, static wx 3.3.4; OSA's osa_sip, osa_news,
// osa_validation and osa_regression views carried over as tabs). Read only.
//
//   oca_models [--data DIR] [--core NAME] [--tab NAME] [--dump]
//
// Tabs: CIP day trade top 10, CIP candidates, Gainers (1 h / 4 h / 24 h), Peak hours, Market, TAM top 10, TAM plans,
// FAM top 10, FAM plans, Validation, Regression (CIP and trader corrections), News (today's items). Each tab is the
// model's own output file as a table: click a column to sort, type to filter. A row's every field shows on the right
// with the coin's hourly prices of the last 7 days and the row's levels (entry, stops, targets). Reloads when a file
// changes (checked every 10 seconds).
// ----------------------------------------------------------- //
#include <wx/wx.h>
#include <wx/dcbuffer.h>
#include <wx/listctrl.h>
#include <wx/notebook.h>
#include <wx/splitter.h>

#include <cmath>
#include <iostream>

#include "cockpit_model.h"
#include "trader_actions.h"
#include "view_common.h"

using namespace ocamon;
namespace ck = ocamon::cockpit;
using json = nlohmann::json;

struct Source {
  std::string tab, path, kind;     // kind: csv, jsonl, json_list (a key holding a list of rows), json_kv (key / value)
  std::string list_key;            // json_list: the key (empty = the document itself)
  std::string note;
};

static std::vector<Source> Sources() {
  return {
      {"CIP day trade", "screeners/cip/reports/cip_daytrade_top10.csv", "csv", "", "the day trade top 10 the trader buys from"},
      {"CIP candidates", "screeners/cip/reports/cip_candidates.csv", "csv", "", "every analyzed coin with its CIP score"},
      {"Gainers 1h", "screeners/cip/reports/cip_gainers_1h.csv", "csv", "", ""},
      {"Gainers 4h", "screeners/cip/reports/cip_gainers_4h.csv", "csv", "", ""},
      {"Gainers 24h", "screeners/cip/reports/cip_gainers_24h.csv", "csv", "", ""},
      {"Peak hours", "screeners/cip/reports/cip_peak_hours.csv", "csv", "", ""},
      {"Market", "screeners/cip/reports/cip_market.json", "json_kv", "", "the CIP market read (regime, breadth)"},
      {"TAM top 10", "screeners/tam/reports/tam_top10.csv", "csv", "", ""},
      {"TAM plans", "screeners/tam/reports/tam_plans.json", "json_list", "active", "the open TAM plans"},
      {"FAM top 10", "screeners/fam/reports/fam_top10.csv", "csv", "", ""},
      {"FAM plans", "screeners/fam/reports/fam_plans.json", "json_list", "active", "the open FAM plans"},
      {"Validation", "screeners/cip/validation/cip_confidence.json", "json_kv", "", "how the CIP picks did (confidence, calibration)"},
      {"Regression CIP", "var/oca_regression/cip/corrections.json", "json_kv", "", "the bounded corrections of the CIP picks"},
      {"Regression trader", "var/oca_regression/trader/corrections.json", "json_kv", "", "the bounded corrections of the trader"},
      {"News", "var/oca_news/@TODAY@.jsonl", "jsonl", "", "today's crypto news items"},
  };
}

struct Table {
  std::vector<std::string> cols;
  std::vector<std::vector<std::string>> rows;
  long long mtime = -1;
  std::string path, error;
};

static std::string Cell(const json &v) {
  if(v.is_null()) return "";
  if(v.is_string()) return v.get<std::string>();
  if(v.is_number_float()) { char b[48]; snprintf(b, sizeof(b), "%.10g", v.get<double>()); return b; }
  return v.dump();
}

static Table LoadTable(const Source &src, const std::string &root, const std::string &today) {
  Table t;
  std::string p = src.path;
  size_t at = p.find("@TODAY@");
  if(at != std::string::npos) p.replace(at, 7, today);
  t.path = root + "/" + p;
  t.mtime = ck::mtime_of(t.path);
  if(t.mtime < 0) { t.error = "no file yet: " + t.path; return t; }
  if(src.kind == "csv") {
    std::ifstream in(t.path);
    std::string head;
    std::getline(in, head);
    auto rows = ck::read_csv(t.path);
    if(!head.empty()) {
      // the header's order (read_csv gives maps)
      std::string cur;
      bool q = false;
      for(char c : head + ",") {
        if(c == '"') q = !q;
        else if(c == ',' && !q) { t.cols.push_back(cur); cur.clear(); }
        else if(c != '\r') cur += c;
      }
    }
    for(auto &r : rows) {
      std::vector<std::string> v;
      for(auto &c : t.cols) v.push_back(r[c]);
      t.rows.push_back(v);
    }
    return t;
  }
  auto add_rows = [&](const std::vector<json> &items) {
    for(auto &it : items) if(it.is_object()) for(auto &kv : it.items()) if(std::find(t.cols.begin(), t.cols.end(), kv.key()) == t.cols.end()) t.cols.push_back(kv.key());
    for(auto &it : items) {
      std::vector<std::string> v;
      for(auto &c : t.cols) v.push_back(it.is_object() && it.contains(c) ? Cell(it[c]) : "");
      t.rows.push_back(v);
    }
  };
  if(src.kind == "jsonl") {
    std::vector<json> items;
    std::ifstream in(t.path);
    std::string l;
    while(std::getline(in, l)) { try { items.push_back(ck::parse_line(l)); } catch(...) {} }
    std::reverse(items.begin(), items.end());     // newest first
    add_rows(items);
    return t;
  }
  json d = ck::read_json(t.path);
  if(d.is_null()) { t.error = "unreadable: " + t.path; return t; }
  if(src.kind == "json_list") {
    json list = src.list_key.empty() ? d : (d.is_object() && d.contains(src.list_key) ? d[src.list_key] : json());
    std::vector<json> items;
    if(list.is_array()) for(auto &x : list) items.push_back(x);
    else if(list.is_object()) for(auto &kv : list.items()) { json x = kv.value(); if(x.is_object() && !x.contains("key")) x["key"] = kv.key(); items.push_back(x); }
    add_rows(items);
    return t;
  }
  // key / value: nested objects flattened one level
  t.cols = {"Key", "Value"};
  std::function<void(const std::string &, const json &, int)> walk = [&](const std::string &k, const json &v, int depth) {
    if(v.is_object() && depth < 2) for(auto &kv : v.items()) walk(k.empty() ? kv.key() : k + "." + kv.key(), kv.value(), depth + 1);
    else {
      std::string s = Cell(v);
      if(s.size() > 400) s = s.substr(0, 400) + "...";
      t.rows.push_back({k, s});
    }
  };
  walk("", d, 0);
  return t;
}

// the coin of a row, and its levels (any numeric column named like a level)
static std::string RowCoin(const Table &t, const std::vector<std::string> &r) {
  for(const char *k : {"Product", "product", "product_id", "Coin", "key"})
    for(size_t i = 0; i < t.cols.size(); i++) if(t.cols[i] == k && i < r.size() && r[i].find('-') != std::string::npos) return r[i];
  for(size_t i = 0; i < t.cols.size(); i++)
    if(t.cols[i] == "products" && i < r.size()) {
      try { json a = json::parse(r[i]); if(a.is_array() && !a.empty() && a[0].is_string()) return a[0].get<std::string>(); } catch(...) {}
    }
  return "";
}

struct Level { std::string name; double v; wxColour c; };

static std::vector<Level> RowLevels(const Table &t, const std::vector<std::string> &r) {
  std::vector<Level> out;
  for(size_t i = 0; i < t.cols.size() && i < r.size(); i++) {
    const std::string &c = t.cols[i];
    std::string l = c;
    for(auto &ch : l) ch = (char)tolower((unsigned char)ch);
    bool stop = l.find("stop") != std::string::npos && l.find("rule") == std::string::npos && l.find("time") == std::string::npos;
    bool target = l.find("target") != std::string::npos || (l.rfind("sell_", 0) == 0 && l.find("part") == std::string::npos && l.find("eta") == std::string::npos && l.find("hit") == std::string::npos);
    bool entry = l == "entry" || l.find("buy_start") != std::string::npos || l.find("add_price") != std::string::npos || l == "entry_low" ||
                 l == "entry_high" || l == "average_entry" || (l.rfind("add_", 0) == 0 && l.find("weight") == std::string::npos && l.find("filled") == std::string::npos);
    if(!stop && !target && !entry) continue;
    double v = ck::fnum(r[i]);
    if(!(v > 0)) continue;
    out.push_back({c, v, stop ? pal.down : target ? pal.up : pal.accent});
  }
  return out;
}

class Chart : public wxPanel {
 public:
  explicit Chart(wxWindow *p) : wxPanel(p) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(wxSize(-1, 240));
    Bind(wxEVT_PAINT, &Chart::OnPaint, this);
    Bind(wxEVT_SIZE, [this](wxSizeEvent &e) { Refresh(); e.Skip(); });
  }
  void Set(const std::string &coin, const std::vector<std::pair<int64_t, double>> &px, const std::vector<Level> &lv) {
    coin_ = coin; px_ = px; lv_ = lv;
    Refresh();
  }

 private:
  std::string coin_;
  std::vector<std::pair<int64_t, double>> px_;
  std::vector<Level> lv_;
  void OnPaint(wxPaintEvent &) {
    wxAutoBufferedPaintDC dc(this);
    dc.SetBackground(wxBrush(pal.surface));
    dc.Clear();
    wxFont small = UiFont(8), mid = UiFont(10, true);
    int W = GetClientSize().GetWidth(), H = GetClientSize().GetHeight();
    if(coin_.empty()) { Text(dc, "Pick a row with a coin to see its prices.", 10, 10, pal.muted, mid); return; }
    Text(dc, coin_ + ": hourly closes, last 7 days", 10, 6, pal.text, mid);
    if(px_.size() < 2) { Text(dc, "No hourly prices in the market cache for this coin.", 10, 30, pal.muted, small); return; }
    double lo = 1e300, hi = -1e300;
    for(auto &p : px_) { lo = std::min(lo, p.second); hi = std::max(hi, p.second); }
    for(auto &l : lv_) if(l.v > lo * 0.5 && l.v < hi * 2) { lo = std::min(lo, l.v); hi = std::max(hi, l.v); }
    if(hi <= lo) hi = lo * 1.01 + 1e-12;
    int left = 10, right = W - 90, top = 28, bot = H - 20;
    int64_t t0 = px_.front().first, t1 = px_.back().first;
    auto X = [&](int64_t t) { return left + (int)((double)(t - t0) / std::max<int64_t>(1, t1 - t0) * (right - left)); };
    auto Y = [&](double v) { return bot - (int)((v - lo) / (hi - lo) * (bot - top)); };
    for(auto &l : lv_) {
      if(l.v < lo || l.v > hi) continue;
      dc.SetPen(wxPen(l.c, 1, wxPENSTYLE_SHORT_DASH));
      dc.DrawLine(left, Y(l.v), right, Y(l.v));
      Text(dc, l.name + " " + Price(l.v), right + 4, Y(l.v) - 6, l.c, small);
    }
    dc.SetPen(wxPen(pal.text, 1));
    for(size_t i = 1; i < px_.size(); i++) dc.DrawLine(X(px_[i - 1].first), Y(px_[i - 1].second), X(px_[i].first), Y(px_[i].second));
    Text(dc, Price(px_.back().second), right + 4, Y(px_.back().second) - 6, pal.text, small);
    Text(dc, Price(hi), right - 60, top - 14, pal.muted, small);
    Text(dc, Price(lo), left, bot + 2, pal.muted, small);
  }
};

static std::vector<std::pair<int64_t, double>> HourlyCloses(const std::string &main_root, const std::string &coin, int64_t now) {
  std::vector<std::pair<int64_t, double>> out;
  for(int back = 7; back >= 0; back--) {
    std::string day = oca::clock::to_et(now - back * 86400LL).date();
    std::ifstream in(main_root + "/var/oca_market/candles/ONE_HOUR/" + day + "/" + coin + ".jsonl");
    std::string l;
    while(std::getline(in, l)) {
      json c;
      try { c = ck::parse_line(l); } catch(...) { continue; }
      std::string st = ck::str(c, "start");
      if(st.size() < 19 || !c.contains("close") || !c["close"].is_number()) continue;
      int64_t d = oca::clock::days_from_civil(std::stoi(st.substr(0, 4)), (unsigned)std::stoi(st.substr(5, 2)), (unsigned)std::stoi(st.substr(8, 2)));
      int64_t t = d * 86400 + std::stoi(st.substr(11, 2)) * 3600 + std::stoi(st.substr(14, 2)) * 60;
      if(out.empty() || t > out.back().first) out.push_back({t, c["close"].get<double>()});
    }
  }
  return out;
}

// The owner's control of the CIP regression corrections (oca_public oca_regression/human.py, the trader's
// regression_apply.h): db/regression/cip/human.json (apply, strength, freeze, reason) and frozen.json
class RegressionBar : public wxPanel {
 public:
  explicit RegressionBar(wxWindow *parent) : wxPanel(parent) {
    wxBoxSizer *s = new wxBoxSizer(wxHORIZONTAL);
    state_ = new wxStaticText(this, wxID_ANY, "");
    state_->SetFont(UiFont(10, true));
    s->Add(state_, 1, wxALIGN_CENTER_VERTICAL);
    const char *labels[] = {"Turn on...", "Turn off...", "Strength...", "Freeze this fit...", "Unfreeze..."};
    for(int i = 0; i < 5; i++) {
      wxButton *b = new wxButton(this, wxID_ANY, labels[i]);
      b->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent &) { Act(i); });
      s->Add(b, 0, wxLEFT, 4);
    }
    SetSizer(s);
  }
  void SetRoot(const std::string &root) { root_ = root; Show(); }

 private:
  std::string root_;
  wxStaticText *state_;
  std::string Dir() { return root_ + "/db/regression/cip"; }
  json Human() { json d = ReadJson(Dir() + "/human.json"); return d.is_object() ? d : json::object(); }
  void Show() {
    json h = Human();
    bool on = h.value("apply", false) == true;
    std::string t = on ? "CIP corrections: ON in the trader" : "CIP corrections: OFF (the trader uses the plan as CIP wrote it)";
    if(on && h.contains("strength") && h["strength"].is_number() && h["strength"].get<double>() < 1) t += ", strength " + Fmt("%.2f", h["strength"].get<double>());
    if(on && h.value("freeze", false) == true) t += ", FROZEN fit";
    if(!h.value("reason", std::string()).empty()) t += " (" + h.value("reason", std::string()) + ")";
    state_->SetLabel(wxString::FromUTF8(t));
    state_->SetForegroundColour(on ? pal.warn : pal.text2);
    Layout();
  }
  void Act(int i) {
    json h = Human();
    std::string what, extra;
    if(i == 0) what = "Turn the CIP corrections ON: the trader applies the current fit to its plan rows (score and levels) from its next cycle.";
    else if(i == 1) what = "Turn the CIP corrections OFF: the trader uses the plan as CIP wrote it.";
    else if(i == 2) {
      extra = AskText(this, "Strength", "Every correction this fraction of its size: 0 to 1 (1 = as fitted).", "Next");
      if(extra.empty()) return;
      double v = atof(extra.c_str());
      if(!(v >= 0 && v <= 1)) { Tell(this, "Strength", "A number from 0 to 1.", MsgKind::error); return; }
      what = "Set the strength of the CIP corrections to " + Fmt("%g", v) + ".";
    } else if(i == 3) {
      if(!std::filesystem::exists(root_ + "/var/oca_regression/cip/corrections.json")) { Tell(this, "Freeze", "There is no fit yet to freeze."); return; }
      what = "Freeze today's fit: the trader keeps applying this fit (when on), whatever later fits say.";
    } else what = "Unfreeze: the trader applies the newest fit again (when on).";
    std::string reason = AskText(this, "Regression corrections", wxString::FromUTF8(what + "\n\nWhy? (recorded)"), "Do it");
    if(reason.empty()) return;
    if(i == 0) h["apply"] = true;
    if(i == 1) h["apply"] = false;
    if(i == 2) h["strength"] = atof(extra.c_str());
    if(i == 3) {
      std::string text = ReadText(root_ + "/var/oca_regression/cip/corrections.json");
      if(text.empty() || !WriteFileAtomic(Dir() + "/frozen.json", text)) { Tell(this, "Freeze", "Could not copy the fit.", MsgKind::error); return; }
      h["freeze"] = true;
    }
    if(i == 4) h["freeze"] = false;
    h["reason"] = reason;
    h["updated"] = EtNow();
    h["by"] = "oca_models";
    if(!WriteFileAtomic(Dir() + "/human.json", h.dump(1) + "\n")) { Tell(this, "Not written", "Could not write human.json.", MsgKind::error); return; }
    const char *acts[] = {"regression_on", "regression_off", "regression_strength", "regression_freeze", "regression_unfreeze"};
    RecordAction(TraderTarget{root_, "-", ""}, {{"action", acts[i]}, {"reason", reason}, {"human", h}});
    Show();
  }
};

class TablePage : public wxPanel {
 public:
  TablePage(wxWindow *parent, const Source &src) : wxPanel(parent), src_(src) {
    wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *bar = new wxBoxSizer(wxHORIZONTAL);
    info_ = new wxStaticText(this, wxID_ANY, "");
    info_->SetForegroundColour(pal.text2);
    filter_ = new wxTextCtrl(this, wxID_ANY, "", wxDefaultPosition, wxSize(220, -1));
    filter_->SetHint("filter");
    bar->Add(info_, 1, wxALIGN_CENTER_VERTICAL);
    bar->Add(filter_, 0, wxLEFT, 8);
    top->Add(bar, 0, wxEXPAND | wxALL, 6);
    if(src.tab == "Regression CIP") {
      regbar_ = new RegressionBar(this);
      top->Add(regbar_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 6);
    }
    wxSplitterWindow *split = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3DSASH);
    list_ = new wxListCtrl(split, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
    wxPanel *right = new wxPanel(split);
    wxBoxSizer *rs = new wxBoxSizer(wxVERTICAL);
    chart_ = new Chart(right);
    rs->Add(chart_, 0, wxEXPAND | wxALL, 4);
    detail_ = new wxTextCtrl(right, wxID_ANY, "", wxDefaultPosition, wxDefaultSize, wxTE_MULTILINE | wxTE_READONLY);
    detail_->SetFont(wxFont(wxFontInfo(9).Family(wxFONTFAMILY_TELETYPE)));
    rs->Add(detail_, 1, wxEXPAND | wxALL, 4);
    right->SetSizer(rs);
    split->SplitVertically(list_, right, -520);
    split->SetSashGravity(0.7);
    split->SetMinimumPaneSize(200);
    top->Add(split, 1, wxEXPAND);
    SetSizer(top);
    filter_->Bind(wxEVT_TEXT, [this](wxCommandEvent &) { Show(); });
    list_->Bind(wxEVT_LIST_COL_CLICK, [this](wxListEvent &e) {
      int c = e.GetColumn();
      asc_ = c == sort_ ? !asc_ : true;
      sort_ = c;
      Show();
    });
    list_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent &e) { Pick((size_t)list_->GetItemData(e.GetIndex())); });
  }
  void Load(const std::string &root, const std::string &main_root, const std::string &today, bool force) {
    if(regbar_) regbar_->SetRoot(root);
    main_root_ = main_root;
    std::string p = src_.path;
    size_t at = p.find("@TODAY@");
    if(at != std::string::npos) p.replace(at, 7, today);
    long long mt = ck::mtime_of(root + "/" + p);
    if(!force && mt == t_.mtime && root == root_) return;
    root_ = root;
    t_ = LoadTable(src_, root, today);
    list_->ClearAll();
    for(size_t i = 0; i < t_.cols.size(); i++) list_->InsertColumn((long)i, wxString::FromUTF8(t_.cols[i]), wxLIST_FORMAT_LEFT, t_.cols[i] == "Value" || t_.cols[i] == "title" || t_.cols[i] == "Reasons" ? 520 : 110);
    Show();
  }
  size_t Rows() const { return t_.rows.size(); }
  const Table &Data() const { return t_; }

 private:
  Source src_;
  Table t_;
  RegressionBar *regbar_ = nullptr;
  std::string root_, main_root_;
  wxStaticText *info_;
  wxTextCtrl *filter_, *detail_;
  wxListCtrl *list_;
  Chart *chart_;
  int sort_ = -1;
  bool asc_ = true;

  void Show() {
    std::string f = filter_->GetValue().Lower().utf8_string();
    std::vector<size_t> idx;
    for(size_t i = 0; i < t_.rows.size(); i++) {
      if(!f.empty()) {
        std::string all;
        for(auto &c : t_.rows[i]) all += c + " ";
        for(auto &ch : all) ch = (char)tolower((unsigned char)ch);
        if(all.find(f) == std::string::npos) continue;
      }
      idx.push_back(i);
    }
    if(sort_ >= 0 && sort_ < (int)t_.cols.size()) {
      std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
        const std::string &x = t_.rows[a][sort_], &y = t_.rows[b][sort_];
        char *ex, *ey;
        double dx = strtod(x.c_str(), &ex), dy = strtod(y.c_str(), &ey);
        bool nx = !x.empty() && *ex == 0, ny = !y.empty() && *ey == 0;
        bool lt = nx && ny ? dx < dy : x < y;
        bool gt = nx && ny ? dx > dy : x > y;
        return asc_ ? lt : gt;
      });
    }
    list_->Freeze();
    list_->DeleteAllItems();
    for(size_t r = 0; r < idx.size(); r++) {
      const auto &row = t_.rows[idx[r]];
      long i = list_->InsertItem((long)r, wxString::FromUTF8(row.empty() ? "" : row[0]));
      for(size_t c = 1; c < row.size(); c++) {
        std::string v = row[c];
        char *end;
        double d = strtod(v.c_str(), &end);
        if(!v.empty() && *end == 0 && v.size() > 9 && v.find('.') != std::string::npos) v = Fmt("%.6g", d);   // a long float
        if(v.size() > 200) v = v.substr(0, 200) + "...";
        list_->SetItem(i, (long)c, wxString::FromUTF8(v));
      }
      list_->SetItemData(i, (long)idx[r]);
    }
    list_->Thaw();
    if(!idx.empty()) { list_->SetItemState(0, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED); Pick(idx[0]); }
    std::string info = src_.note.empty() ? "" : src_.note + ".  ";
    info += t_.error.empty() ? std::to_string(idx.size()) + " of " + std::to_string(t_.rows.size()) + " rows from " + t_.path + ", written " +
                                   ck::age_text(t_.mtime < 0 ? -1 : (long long)time(nullptr) - t_.mtime)
                             : t_.error;
    info_->SetLabel(wxString::FromUTF8(info));
  }
  void Pick(size_t i) {
    if(i >= t_.rows.size()) return;
    const auto &r = t_.rows[i];
    std::string d;
    for(size_t c = 0; c < t_.cols.size() && c < r.size(); c++) d += t_.cols[c] + ": " + r[c] + "\n";
    detail_->ChangeValue(wxString::FromUTF8(d));
    std::string coin = RowCoin(t_, r);
    chart_->Set(coin, coin.empty() ? std::vector<std::pair<int64_t, double>>() : HourlyCloses(main_root_, coin, (int64_t)time(nullptr)), RowLevels(t_, r));
  }
};

class ModelsFrame : public wxFrame {
 public:
  ModelsFrame(const std::string &main_root, const std::string &core, const std::string &tab)
      : wxFrame(nullptr, wxID_ANY, "OCA models"), main_root_(main_root), timer_(this) {
    SetOcaIcons(this);
    AddOcaHelpMenu(this);
    wxPanel *p = new wxPanel(this);
    p->SetBackgroundColour(pal.bg);
    wxBoxSizer *top = new wxBoxSizer(wxVERTICAL);
    wxBoxSizer *bar = new wxBoxSizer(wxHORIZONTAL);
    wxStaticText *title = new wxStaticText(p, wxID_ANY, "OCA models");
    title->SetFont(UiFont(13, true));
    bar->Add(title, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    roots_ = DataRoots(main_root);
    root_ = RootChoice(p, roots_, core);
    KeepRootsFresh(this, root_, &roots_, main_root);
    bar->Add(root_, 0, wxALIGN_CENTER_VERTICAL);
    top->Add(bar, 0, wxEXPAND | wxALL, 8);
    nb_ = new wxNotebook(p, wxID_ANY);
    for(auto &s : Sources()) {
      TablePage *tp = new TablePage(nb_, s);
      pages_.push_back(tp);
      nb_->AddPage(tp, wxString::FromUTF8(s.tab));
      if(s.tab == tab) nb_->SetSelection(nb_->GetPageCount() - 1);
    }
    top->Add(nb_, 1, wxEXPAND | wxALL, 6);
    p->SetSizer(top);
    root_->Bind(wxEVT_CHOICE, [this](wxCommandEvent &) { Reload(true); });
    Bind(wxEVT_TIMER, [this](wxTimerEvent &) { Reload(false); });
    timer_.Start(10000);
    OpenSize(this, wxSize(1500, 940));
    Reload(true);
  }

 private:
  std::string main_root_;
  std::vector<DataRoot> roots_;
  wxChoice *root_;
  wxNotebook *nb_;
  std::vector<TablePage *> pages_;
  wxTimer timer_;
  void Reload(bool force) {
    std::string today = oca::clock::to_et((int64_t)time(nullptr)).date();
    std::string root = roots_[std::max(0, root_->GetSelection())].root;
    for(auto *p : pages_) p->Load(root, main_root_, today, force);
    SetTitle(wxString::FromUTF8("OCA models: " + roots_[std::max(0, root_->GetSelection())].label));
  }
};

class App : public wxApp {
 public:
  bool OnInit() override {
    std::string data, core, tab;
    bool dump = false;
    for(int i = 1; i < argc; i++) {
      std::string a = argv[i].utf8_string();
      auto val = [&](const char *name, std::string &out) {
        std::string n = std::string("--") + name;
        if(a == n && i + 1 < argc) { out = argv[++i].utf8_string(); return true; }
        if(a.rfind(n + "=", 0) == 0) { out = a.substr(n.size() + 1); return true; }
        return false;
      };
      if(val("data", data) || val("core", core) || val("tab", tab)) continue;
      if(a == "--dump") dump = true;
      else if(a == "--help" || a == "-h") { printf("usage: oca_models [--data DIR] [--core NAME] [--tab NAME] [--dump]\n"); return false; }
    }
    if(data.empty()) data = MainRoot();
    pal.Load();
    if(dump) {
      std::string root = data;
      for(auto &d : DataRoots(data)) if(d.name == core) root = d.root;
      std::string today = oca::clock::to_et((int64_t)time(nullptr)).date();
      for(auto &s : Sources()) {
        if(!tab.empty() && s.tab != tab) continue;
        Table t = LoadTable(s, root, today);
        std::cout << "== " << s.tab << ": " << (t.error.empty() ? std::to_string(t.rows.size()) + " rows, " + std::to_string(t.cols.size()) + " columns (" + t.path + ")" : t.error) << "\n";
        if(!t.rows.empty()) {
          std::string coin = RowCoin(t, t.rows[0]);
          auto lv = RowLevels(t, t.rows[0]);
          std::cout << "   first row coin " << (coin.empty() ? "-" : coin) << ", " << lv.size() << " levels, " << (coin.empty() ? 0 : HourlyCloses(data, coin, (int64_t)time(nullptr)).size()) << " hourly prices\n";
        }
      }
      return false;
    }
    (new ModelsFrame(data, core, tab))->Show();
    return true;
  }
};

wxIMPLEMENT_APP(App);
